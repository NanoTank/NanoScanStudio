// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagetile.h"

#include "activejobstore.h"

#include <QtEndian>

#include <array>
#include <span>

namespace NanoScanStudio::ImageDisplay {
namespace {

using Capture::ByteOrder;
using Capture::Format;
using Capture::Frame;

constexpr int ReadBytes = 32 * 1024;
constexpr int MaxSampleGap = 256;

int channels(const Frame &frame)
{
    return frame.format == Format::Rgb ? 3 : 1;
}

// Byte-interleaved bit groups at depth 1, sample-interleaved pixels otherwise.
qint64 byteOffset(const Frame &frame, qint64 x)
{
    return channels(frame) * (frame.depth == 1 ? x / 8 : x * (frame.depth / 8));
}

int sample(const uchar *data, const Frame &frame, ByteOrder order, qint64 x, int channel)
{
    if (frame.depth == 1) {
        const bool set = data[channel] & (0x80 >> (x % 8));
        return (set != (frame.format == Format::Gray)) ? 65535 : 0;
    }
    if (frame.depth == 8)
        return data[channel] * 257;
    const auto *word = data + 2 * channel;
    return order == ByteOrder::LittleEndian ? qFromLittleEndian<quint16>(word) : qFromBigEndian<quint16>(word);
}

bool readExactly(const Capture::Page &page, qint64 offset, std::span<char> buffer)
{
    while (!buffer.empty()) {
        const auto count = page.read(offset, buffer);
        if (count <= 0)
            return false;
        offset += count;
        buffer = buffer.subspan(size_t(count));
    }
    return true;
}

qint64 tap(qint64 start, qint64 step, int limit, int index, int count)
{
    const qint64 span = qMin(step, limit - start);
    // Midpoints of one or two subintervals, including partial cells at the edge.
    return start + ((2 * index + 1) * span) / (2 * count);
}

using Color = std::array<int, 3>;
using Line = std::array<Color, TilePixels>;
using Columns = std::array<qint64, TilePixels * 2>;

bool accumulate(const Capture::Page &page, const Frame &frame, qint64 rowOffset, const Columns &columns,
                int taps, int count, Line &line, std::span<char> buffer, const std::atomic_bool &cancelled)
{
    const int groupBytes = channels(frame) * (frame.depth == 16 ? 2 : 1);
    const int plane = frame.format >= Format::Red ? int(frame.format) - int(Format::Red) : 0;
    const auto order = page.image().byteOrder;
    for (int first = 0; first < count;) {
        if (cancelled.load(std::memory_order_relaxed))
            return false;
        const qint64 begin = byteOffset(frame, columns[first]);
        qint64 end = begin + groupBytes;
        int next = first + 1;
        for (; next < count; ++next) {
            const qint64 offset = byteOffset(frame, columns[next]);
            if (offset - end > MaxSampleGap || offset + groupBytes - begin > qint64(buffer.size()))
                break;
            end = offset + groupBytes;
        }
        if (!readExactly(page, rowOffset + begin, buffer.first(size_t(end - begin))))
            return false;
        for (int i = first; i < next; ++i) {
            const auto *data = reinterpret_cast<const uchar *>(buffer.data()) + (byteOffset(frame, columns[i]) - begin);
            for (int c = 0; c < channels(frame); ++c)
                line[i / taps][plane + c] += sample(data, frame, order, columns[i], c);
        }
        first = next;
    }
    return true;
}

} // namespace

QImage renderTile(const Capture::Page &page, const Tile &tile, const std::atomic_bool &cancelled)
{
    const auto &frames = page.image().frames;
    const int width = frames.front().width;
    const int height = int(frames.front().height());
    if (tile.column < 0 || tile.row < 0 || tile.stepX <= 0 || tile.stepY <= 0
        || tile.stepX > width || tile.stepY > height
        || tile.column > (width - 1) / tile.stepX / TilePixels
        || tile.row > (height - 1) / tile.stepY / TilePixels)
        return {};

    const qint64 x0 = tile.column * tile.stepX * TilePixels;
    const qint64 y0 = tile.row * tile.stepY * TilePixels;
    const int columns = int(qMin(qint64(TilePixels), (width - 1 - x0) / tile.stepX + 1));
    const int rows = int(qMin(qint64(TilePixels), (height - 1 - y0) / tile.stepY + 1));
    QImage output(columns, rows, QImage::Format_RGB32);
    if (output.isNull())
        return {};

    // Sparse taps bound overview work. At step 2 this averages both source samples.
    // Wide source gaps use a single tap to avoid excessive small reads.
    const int tapsX = tile.stepX > 1 && tile.stepX <= 64 ? 2 : 1;
    const int tapsY = tile.stepY > 1 && tile.stepY <= 64 ? 2 : 1;
    const int count = tapsX * tapsY;
    const bool gray = frames.front().format == Format::Gray;
    Columns xs;
    for (int x = 0; x < columns; ++x)
        for (int n = 0; n < tapsX; ++n)
            xs[x * tapsX + n] = tap(x0 + x * tile.stepX, tile.stepX, width, n, tapsX);

    std::array<char, ReadBytes> buffer;
    for (int y = 0; y < rows; ++y) {
        Line line{};
        for (int n = 0; n < tapsY; ++n) {
            const qint64 row = tap(y0 + y * tile.stepY, tile.stepY, height, n, tapsY);
            qint64 offset = 0;
            for (const auto &frame : frames) {
                if (!accumulate(page, frame, offset + row * frame.stride, xs, tapsX, columns * tapsX,
                                line, buffer, cancelled))
                    return {};
                offset += frame.bytes;
            }
        }
        auto *pixels = reinterpret_cast<QRgb *>(output.scanLine(y));
        for (int x = 0; x < columns; ++x) {
            const auto toDisplay = [count](int sum) { return (sum + (257 * count) / 2) / (257 * count); };
            const int red = toDisplay(line[x][0]);
            pixels[x] = gray ? qRgb(red, red, red) : qRgb(red, toDisplay(line[x][1]), toDisplay(line[x][2]));
        }
    }
    return output;
}

} // namespace NanoScanStudio::ImageDisplay
