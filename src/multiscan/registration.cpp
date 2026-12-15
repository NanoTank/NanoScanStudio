// SPDX-License-Identifier: GPL-3.0-or-later
#include "registration.h"
#include "samplewindow.h"

#include <algorithm>
#include <cmath>

namespace NanoScanStudio::MultiScan::Detail {
namespace {

constexpr int SearchRadius = 16;
constexpr int Padding = SearchRadius + 2;
constexpr double Agreement = 0.45;

struct Patch
{
    int x;
    int y;
    int column;
    int row;
    std::vector<float> pixels;
};

bool luminance(const SampleWindow &reader, int channels, int x, int y, int size, std::vector<float> &pixels)
{
    pixels.resize(size_t(size) * size);
    std::array<quint16, (40 + 2 * Padding) * 3> samples;
    for (int row = 0; row < size; ++row) {
        if (!reader.read(x, y + row, size, samples.data()))
            return false;
        for (int i = 0; i < size; ++i) {
            const auto *pixel = samples.data() + i * channels;
            // A weighted registration signal in the input's encoded tonal space.
            const float light = channels == 1 ? pixel[0] : 0.2126f * pixel[0] + 0.7152f * pixel[1] + 0.0722f * pixel[2];
            pixels[row * size + i] = light / 65535.0f;
        }
    }
    return true;
}

double texture(const std::vector<float> &pixels, int size)
{
    double xx = 0, yy = 0, xy = 0;
    for (int y = 1; y < size - 1; ++y) {
        for (int x = 1; x < size - 1; ++x) {
            const float dx = pixels[y * size + x + 1] - pixels[y * size + x - 1];
            const float dy = pixels[(y + 1) * size + x] - pixels[(y - 1) * size + x];
            xx += dx * dx;
            yy += dy * dy;
            xy += dx * dy;
        }
    }
    // The smaller eigenvalue rejects patches with only one discernible edge direction.
    return (xx + yy - std::hypot(xx - yy, 2 * xy)) / (2 * (size - 2) * (size - 2));
}

Error selectPatches(const Capture::Page &page, int width, int height, int size, Status &status,
                    std::vector<Patch> &patches)
{
    const SampleWindow reader(page);
    const int usableWidth = width - 2 * Padding - size + 1;
    const int usableHeight = height - 2 * Padding - size + 1;
    const int columns = std::clamp(usableWidth / size, 2, 5);
    const int rows = std::clamp(usableHeight / size, 2, 5);
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            if (status.cancelled.load(std::memory_order_relaxed))
                return Error::Cancelled;
            Patch best{};
            double strongest = 0.000025;
            std::vector<float> pixels;
            for (int sy = 0; sy < 3; ++sy) {
                for (int sx = 0; sx < 3; ++sx) {
                    const int x = Padding + qint64(usableWidth) * (6 * column + 2 * sx + 1) / (6 * columns);
                    const int y = Padding + qint64(usableHeight) * (6 * row + 2 * sy + 1) / (6 * rows);
                    if (!luminance(reader, channels(page), x, y, size, pixels))
                        return Error::SourceRead;
                    const double strength = texture(pixels, size);
                    if (strength > strongest) {
                        strongest = strength;
                        best.x = x;
                        best.y = y;
                        best.column = column;
                        best.row = row;
                        best.pixels.swap(pixels);
                    }
                }
            }
            if (!best.pixels.empty())
                patches.push_back(std::move(best));
        }
    }
    return Error::None;
}

struct Correlation
{
    double score;
    double meanDifference;
    double contrastRatio;
};

template<typename Pixel>
Correlation correlate(const Patch &patch, int size, int step, Pixel movingPixel)
{
    double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
    for (int y = 0; y < size; y += step) {
        for (int x = 0; x < size; x += step) {
            const double reference = patch.pixels[y * size + x];
            const double moving = movingPixel(x, y);
            a += reference;
            b += moving;
            aa += reference * reference;
            bb += moving * moving;
            ab += reference * moving;
        }
    }
    const int count = (size / step) * (size / step);
    const double varianceA = aa - a * a / count;
    const double varianceB = bb - b * b / count;
    if (varianceA <= 0 || varianceB <= 0)
        return {-1, 0, 0};
    return {(ab - a * b / count) / std::sqrt(varianceA * varianceB),
            std::abs(a - b) / count, std::sqrt(varianceB / varianceA)};
}

// Catmull–Rom evaluates the registration objective at fractional shifts.
// The output raster is resampled independently from the original measurements.
std::array<float, 4> cubic(float t)
{
    return {-0.5f * t * (1 - t) * (1 - t), 1 + t * t * (1.5f * t - 2.5f),
            t * (0.5f + t * (2 - 1.5f * t)), -0.5f * t * t * (1 - t)};
}

Correlation fractional(const Patch &patch, int size, const std::vector<float> &moving, double dx, double dy)
{
    const int ix = std::floor(dx);
    const int iy = std::floor(dy);
    const auto wx = cubic(dx - ix);
    const auto wy = cubic(dy - iy);
    const int stride = size + 2 * Padding;
    return correlate(patch, size, 1, [&](int x, int y) {
        const auto *pixel = moving.data() + (y + Padding + iy - 1) * stride + x + Padding + ix - 1;
        float value = 0;
        for (int j = 0; j < 4; ++j) {
            const auto *line = pixel + j * stride;
            value += wy[j] * (wx[0] * line[0] + wx[1] * line[1] + wx[2] * line[2] + wx[3] * line[3]);
        }
        return value;
    });
}

struct Offset
{
    double x;
    double y;
    int column;
    int row;
};

std::optional<Offset> match(const Patch &patch, int size, const std::vector<float> &moving)
{
    constexpr int Grid = 2 * SearchRadius + 1;
    const int stride = size + 2 * Padding;
    std::array<double, Grid * Grid> scores;
    double best = -2;
    int ix = 0, iy = 0;
    for (int sy = -SearchRadius; sy <= SearchRadius; ++sy) {
        for (int sx = -SearchRadius; sx <= SearchRadius; ++sx) {
            const double score = correlate(patch, size, 2, [&](int x, int y) {
                return moving[(y + Padding + sy) * stride + x + Padding + sx];
            }).score;
            scores[(sy + SearchRadius) * Grid + sx + SearchRadius] = score;
            if (score > best) {
                best = score;
                ix = sx;
                iy = sy;
            }
        }
    }
    if (best < 0.65 || std::abs(ix) == SearchRadius || std::abs(iy) == SearchRadius)
        return {};
    for (int y = -SearchRadius; y <= SearchRadius; ++y) {
        for (int x = -SearchRadius; x <= SearchRadius; ++x) {
            if ((std::abs(x - ix) > 2 || std::abs(y - iy) > 2)
                && scores[(y + SearchRadius) * Grid + x + SearchRadius] > best - 0.008)
                return {};
        }
    }

    double dx = ix, dy = iy;
    auto peak = fractional(patch, size, moving, dx, dy);
    for (double step = 0.5; step >= 1.0 / 64; step /= 2) {
        const double centerX = dx, centerY = dy;
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                if (x == 0 && y == 0)
                    continue;
                const double sx = centerX + x * step;
                const double sy = centerY + y * step;
                if (std::abs(sx) >= SearchRadius || std::abs(sy) >= SearchRadius)
                    continue;
                const auto score = fractional(patch, size, moving, sx, sy);
                if (score.score > peak.score + 1e-10) {
                    peak = score;
                    dx = sx;
                    dy = sy;
                }
            }
        }
    }
    if (peak.score < 0.81 || peak.meanDifference > 0.025 || peak.contrastRatio < 0.78 || peak.contrastRatio > 1.28)
        return {};
    return Offset{dx, dy, patch.column, patch.row};
}

double median(std::vector<double> &values)
{
    std::ranges::sort(values);
    const auto middle = values.size() / 2;
    return (values[middle] + values[(values.size() - 1) / 2]) / 2;
}

Sample agreement(const std::vector<Offset> &matches, int tested)
{
    Sample result{Alignment::Unreliable, 0, 0, 0, int(matches.size()), tested};
    if (matches.size() < 4)
        return result;
    const auto agrees = [](const Offset &a, const Offset &b) {
        return std::hypot(a.x - b.x, a.y - b.y) <= Agreement;
    };
    const auto support = [&](const Offset &point) {
        return std::ranges::count_if(matches, [&](const Offset &other) { return agrees(point, other); });
    };
    const auto center = std::ranges::max_element(matches, {}, support);
    std::vector<double> xs, ys;
    int minX = 5, maxX = -1, minY = 5, maxY = -1;
    for (const auto &offset : matches) {
        if (!agrees(*center, offset))
            continue;
        xs.push_back(offset.x);
        ys.push_back(offset.y);
        minX = std::min(minX, offset.column);
        maxX = std::max(maxX, offset.column);
        minY = std::min(minY, offset.row);
        maxY = std::max(maxY, offset.row);
    }
    result.agreeingPatches = int(xs.size());
    const int consistent = result.agreeingPatches;
    if (consistent < 4 || tested - consistent > std::max(1, tested / 5)
        || int(matches.size()) - consistent > 1 || minX == maxX || minY == maxY) {
        result.alignment = Alignment::LocallyInconsistent;
        return result;
    }
    result.alignment = Alignment::Registered;
    result.dx = median(xs);
    result.dy = median(ys);
    return result;
}

} // namespace

Error registerPages(const std::vector<Capture::PageRef> &pages, int width, int height,
                    Status &status, Result &result)
{
    const int count = int(pages.size());
    const int size = std::min(width, height) >= 128 ? 40 : 24;
    const int total = count * (count - 1);
    int completed = 0;
    int best = 0;
    for (int reference = 0; reference < count; ++reference) {
        std::vector<Patch> patches;
        if (const auto error = selectPatches(*pages[reference], width, height, size, status, patches);
            error != Error::None)
            return error;
        std::vector<Sample> samples(count);
        samples[reference] = {Alignment::Reference};
        int accepted = 1;
        for (int i = 0; i < count; ++i) {
            if (i == reference)
                continue;
            const SampleWindow reader(*pages[i]);
            std::vector<Offset> matches;
            std::vector<float> moving;
            for (size_t p = 0; p < patches.size() && patches.size() >= 4; ++p) {
                if (status.cancelled.load(std::memory_order_relaxed))
                    return Error::Cancelled;
                const auto &patch = patches[p];
                if (!luminance(reader, channels(*pages[i]), patch.x - Padding, patch.y - Padding,
                               size + 2 * Padding, moving))
                    return Error::SourceRead;
                if (auto offset = match(patch, size, moving))
                    matches.push_back(*offset);
                status.progress.store((completed * 350 + int((p + 1) * 350 / patches.size())) / total,
                                      std::memory_order_relaxed);
            }
            ++completed;
            samples[i] = agreement(matches, int(patches.size()));
            accepted += samples[i].alignment == Alignment::Registered;
        }
        if (accepted > best) {
            best = accepted;
            result.samples = std::move(samples);
            result.reference = reference;
        }
        if (accepted == count)
            break;
    }
    if (best <= count / 2)
        return Error::UnreliableAlignment;
    status.progress.store(350, std::memory_order_relaxed);
    return Error::None;
}

} // namespace NanoScanStudio::MultiScan::Detail
