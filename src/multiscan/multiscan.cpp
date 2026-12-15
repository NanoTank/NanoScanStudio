// SPDX-License-Identifier: GPL-3.0-or-later
#include "multiscan.h"
#include "registration.h"
#include "samplewindow.h"

#include <QPromise>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace NanoScanStudio::MultiScan {
namespace {

using Detail::channels;
using Detail::SampleWindow;

constexpr int TileWidth = 2048;
constexpr int BandBytes = 4 * 1024 * 1024;
constexpr int MaxRowBytes = 16 * 1024 * 1024;

struct Kernel
{
    int first;
    int count = 1;
    std::array<float, 6> weights{1};

    int last() const { return first + count - 1; }
};

double sinc(double x)
{
    if (x == 0)
        return 1;
    const double radians = std::numbers::pi * x;
    return std::sin(radians) / radians;
}

Kernel lanczos(double offset)
{
    Kernel kernel{int(std::floor(offset))};
    if (offset == kernel.first)
        return kernel;

    kernel.first -= 2;
    kernel.count = 6;
    float sum = 0;
    for (int i = 0; i < kernel.count; ++i) {
        const double distance = offset - (kernel.first + i);
        kernel.weights[i] = sinc(distance) * sinc(distance / 3);
        sum += kernel.weights[i];
    }
    for (auto &weight : kernel.weights)
        weight /= sum;
    return kernel;
}

struct Source
{
    SampleWindow reader;
    Kernel x;
    Kernel y;
};

class Tile
{
public:
    Tile(const Source &source, int x, int length, int width, int height, int components)
        : firstX(std::max(x, -source.x.first))
        , endX(std::min(x + length, width - source.x.last()))
        , firstY(std::max(0, -source.y.first))
        , endY(std::min(height, height - source.y.last()))
        , m_source(source)
        , m_components(components)
        , m_row(size_t(std::max(0, endX - firstX)) * components)
    {
        m_keys.fill(-1);
        for (int i = 0; i < source.y.count; ++i)
            m_cache[i].resize(m_row.size());
    }

    bool read(int y)
    {
        if (y < firstY || y >= endY || m_row.empty())
            return true;
        const auto &kernel = m_source.y;
        for (int j = 0; j < kernel.count; ++j) {
            const int sourceY = y + kernel.first + j;
            const int slot = sourceY % kernel.count;
            if (m_keys[slot] != sourceY) {
                if (!horizontal(sourceY, m_cache[slot]))
                    return false;
                m_keys[slot] = sourceY;
            }
        }
        if (kernel.count == 1) {
            values = m_cache[0].data();
        } else {
            std::ranges::fill(m_row, 0.0f);
            for (int j = 0; j < kernel.count; ++j) {
                const auto &line = m_cache[(y + kernel.first + j) % kernel.count];
                for (size_t s = 0; s < m_row.size(); ++s)
                    m_row[s] += kernel.weights[j] * line[s];
            }
            values = m_row.data();
        }
        return true;
    }

    const float *pixel(int x, int y) const
    {
        if (x < firstX || x >= endX || y < firstY || y >= endY)
            return nullptr;
        return values + (x - firstX) * m_components;
    }

private:
    bool horizontal(int y, std::vector<float> &line) const
    {
        const auto &kernel = m_source.x;
        const int length = endX - firstX + kernel.count - 1;
        std::array<quint16, (TileWidth + 5) * 3> buffer;
        static_assert(TileWidth + 5 <= SampleWindow::MaxPixels);
        if (!m_source.reader.read(firstX + kernel.first, y, length, buffer.data()))
            return false;
        if (kernel.count == 1) {
            std::copy_n(buffer.data(), line.size(), line.data());
        } else {
            std::ranges::fill(line, 0.0f);
            for (int i = 0; i < kernel.count; ++i) {
                const auto *pixels = buffer.data() + i * m_components;
                for (size_t s = 0; s < line.size(); ++s)
                    line[s] += kernel.weights[i] * pixels[s];
            }
        }
        return true;
    }

    const int firstX;
    const int endX;
    const int firstY;
    const int endY;
    const Source &m_source;
    const int m_components;
    std::vector<float> m_row;
    std::array<std::vector<float>, 6> m_cache;
    std::array<int, 6> m_keys;
    const float *values = nullptr;
};

float median(std::array<float, 5> values, int count)
{
    std::sort(values.begin(), values.begin() + count);
    return (values[count / 2] + values[(count - 1) / 2]) * 0.5f;
}

void average(const std::array<const float *, 5> &pixels, int count, int components,
             quint16 *output, qint64 &rejected)
{
    std::array<bool, 5> outlier{};
    int kept = count;
    if (count >= 3) {
        for (int c = 0; c < components; ++c) {
            std::array<float, 5> values{};
            for (int i = 0; i < count; ++i)
                values[i] = pixels[i][c];
            const float center = median(values, count);
            for (int i = 0; i < count; ++i)
                values[i] = std::abs(values[i] - center);
            const float limit = std::max(8.0f * 257, 5.0f * median(values, count));
            for (int i = 0; i < count; ++i)
                outlier[i] |= values[i] > limit;
        }
        kept -= std::count(outlier.begin(), outlier.end(), true);
        if (kept <= count / 2) {
            outlier.fill(false);
            kept = count;
        }
    }

    rejected += count - kept;
    for (int c = 0; c < components; ++c) {
        float sum = 0;
        for (int i = 0; i < count; ++i) {
            if (!outlier[i])
                sum += pixels[i][c];
        }
        output[c] = quint16(std::clamp(sum / kept, 0.0f, 65535.0f) + 0.5f);
    }
}

Error merge(const std::vector<Capture::PageRef> &pages, int width, int height, int components,
            Capture::Writer &writer, Status &status, Result &result)
{
    std::vector<Source> sources;
    for (size_t i = 0; i < pages.size(); ++i) {
        const auto &sample = result.samples[i];
        if (sample.alignment != Alignment::Reference && sample.alignment != Alignment::Registered)
            continue;
        const auto x = lanczos(sample.dx);
        const auto y = lanczos(sample.dy);
        auto &coverage = result.coverage;
        coverage.left = std::max(coverage.left, -x.first);
        coverage.top = std::max(coverage.top, -y.first);
        coverage.right = std::max(coverage.right, x.last());
        coverage.bottom = std::max(coverage.bottom, y.last());
        sources.push_back({SampleWindow(*pages[i]), x, y});
    }

    const int stride = width * components;
    const int bandHeight = std::min(height, std::max(1, BandBytes / (2 * stride)));
    std::vector<quint16> band(size_t(stride) * bandHeight);
    for (int y0 = 0; y0 < height;) {
        const int rows = std::min(bandHeight, height - y0);
        for (int x0 = 0; x0 < width; x0 += TileWidth) {
            const int length = std::min(TileWidth, width - x0);
            std::vector<Tile> tiles;
            tiles.reserve(sources.size());
            for (const auto &source : sources)
                tiles.emplace_back(source, x0, length, width, height, components);
            for (int dy = 0; dy < rows; ++dy) {
                if (status.cancelled.load(std::memory_order_relaxed))
                    return Error::Cancelled;
                const int y = y0 + dy;
                for (auto &tile : tiles) {
                    if (!tile.read(y))
                        return Error::SourceRead;
                }
                auto *output = band.data() + size_t(dy) * stride + x0 * components;
                for (int dx = 0; dx < length; ++dx) {
                    std::array<const float *, 5> pixels;
                    int count = 0;
                    for (const auto &tile : tiles) {
                        if (const auto *pixel = tile.pixel(x0 + dx, y))
                            pixels[count++] = pixel;
                    }
                    average(pixels, count, components, output + dx * components, result.rejectedMeasurements);
                }
                const qint64 done = qint64(y0) * width + qint64(x0) * rows + qint64(dy + 1) * length;
                status.progress.store(350 + done * 640 / (qint64(width) * height), std::memory_order_relaxed);
            }
        }
        const QByteArrayView bytes(reinterpret_cast<const char *>(band.data()), qsizetype(rows) * stride * 2);
        for (qsizetype offset = 0; offset < bytes.size(); offset += Capture::BlockBytes) {
            if (status.cancelled.load(std::memory_order_relaxed))
                return Error::Cancelled;
            result.storageProblem = writer.append(bytes.sliced(offset, std::min<qsizetype>(Capture::BlockBytes,
                                                                                            bytes.size() - offset)));
            if (result.storageProblem.error != Capture::Error::None)
                return Error::Storage;
        }
        y0 += rows;
    }
    return Error::None;
}

Error process(const std::vector<Capture::PageRef> &pages, const std::shared_ptr<const Capture::JobStore> &store,
              Status &status, Result &result)
{
    if (status.cancelled.load(std::memory_order_relaxed))
        return Error::Cancelled;
    if (!store || (pages.size() != 3 && pages.size() != 5)
        || std::ranges::any_of(pages, [](const auto &page) { return !page; }))
        return Error::IncompatibleInputs;
    const auto &first = *pages.front();
    const auto &firstFrame = first.image().frames.front();
    const int width = firstFrame.width;
    const int height = firstFrame.height();
    const int components = channels(first);
    for (size_t i = 0; i < pages.size(); ++i) {
        const auto &page = *pages[i];
        const auto &frame = page.image().frames.front();
        if (frame.width != width || frame.height() != height || frame.depth != firstFrame.depth
            || channels(page) != components || page.image().geometry != first.image().geometry
            || page.iccProfile() != first.iccProfile()
            || std::any_of(pages.begin(), pages.begin() + i, [&](const auto &prior) {
                return prior->target() == page.target();
            }))
            return Error::IncompatibleInputs;
    }

    const qint64 rowBytes = qint64(width) * components * 2;
    if (rowBytes > MaxRowBytes || height > Capture::MaxImageBytes / rowBytes)
        return Error::SizeLimit;
    if (std::min(width, height) < 96)
        return Error::UnreliableAlignment;
    if (const auto error = Detail::registerPages(pages, width, height, status, result); error != Error::None)
        return error;

    const qint64 bytes = rowBytes * height;
    const auto job = store->createJob(result.storageProblem);
    if (!job)
        return Error::Storage;
    auto writer = Capture::Writer::open(job->target(), result.storageProblem);
    if (!writer)
        return Error::Storage;
    result.storageProblem = writer->checkSpace(bytes, Capture::Stage::Prepare);
    if (result.storageProblem.error != Capture::Error::None)
        return Error::Storage;
    if (const auto error = merge(pages, width, height, components, *writer, status, result); error != Error::None)
        return error;

    result.storageProblem = writer->finish(bytes);
    if (result.storageProblem.error != Capture::Error::None)
        return Error::Storage;
    writer.reset(); // Release the writer's exclusive job lock before validating.
    const auto &reference = *pages[result.reference];
    const Capture::Image image{Capture::byteOrder(16), reference.image().geometry,
        {{components == 1 ? Capture::Format::Gray : Capture::Format::Rgb, width, 16, int(rowBytes), height, true, bytes}},
        bytes, {}, reference.image().startedGeometry};
    auto validated = job->validate(Capture::encodeImage(image), reference.iccProfile());
    if (validated.problem.error != Capture::Error::None) {
        result.storageProblem = validated.problem;
        return Error::Storage;
    }
    if (status.cancelled.load(std::memory_order_relaxed))
        return Error::Cancelled;
    result.page = std::move(validated.page);
    status.progress.store(1000, std::memory_order_relaxed);
    return Error::None;
}

} // namespace

Task start(std::vector<Capture::PageRef> pages, std::shared_ptr<const Capture::JobStore> store)
{
    auto status = std::make_shared<Status>();
    auto promise = std::make_shared<QPromise<Result>>();
    promise->start();
    auto future = promise->future();
    QThreadPool::globalInstance()->start([pages = std::move(pages), store = std::move(store), status, promise] {
        Result result;
        try {
            result.error = process(pages, store, *status, result);
        } catch (const std::bad_alloc &) {
            result.error = Error::SizeLimit;
        }
        promise->addResult(std::move(result));
        promise->finish();
    });
    return {std::move(future), std::move(status)};
}

} // namespace NanoScanStudio::MultiScan
