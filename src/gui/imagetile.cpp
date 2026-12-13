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
constexpr int MaxAxisTaps = 32;
constexpr int MaxBoxSamples = 32;

struct Columns
{
    std::array<qint64, TilePixels * MaxAxisTaps> positions;
    std::array<int, TilePixels * MaxAxisTaps> cells;
    std::array<int, TilePixels> counts;
    int size = 0;
};

bool accumulate(const Capture::Page &page, const Frame &frame, qint64 rowOffset, const Columns &columns,
                Line &line, std::span<char> buffer, const std::atomic_bool &cancelled)
{
    const int groupBytes = channels(frame) * (frame.depth == 16 ? 2 : 1);
    const int plane = frame.format >= Format::Red ? int(frame.format) - int(Format::Red) : 0;
    const auto order = page.image().byteOrder;
    for (int first = 0; first < columns.size;) {
        if (cancelled.load(std::memory_order_relaxed))
            return false;
        const qint64 begin = byteOffset(frame, columns.positions[first]);
        qint64 end = begin + groupBytes;
        int next = first + 1;
        for (; next < columns.size; ++next) {
            const qint64 offset = byteOffset(frame, columns.positions[next]);
            if (offset - end > MaxSampleGap || offset + groupBytes - begin > qint64(buffer.size()))
                break;
            end = offset + groupBytes;
        }
        if (!readExactly(page, rowOffset + begin, buffer.first(size_t(end - begin))))
            return false;
        for (int i = first; i < next; ++i) {
            const auto *data = reinterpret_cast<const uchar *>(buffer.data()) + (byteOffset(frame, columns.positions[i]) - begin);
            for (int c = 0; c < channels(frame); ++c)
                line[columns.cells[i]][plane + c] += sample(data, frame, order, columns.positions[i], c);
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

    // Average each actual source cell when the footprint is small enough.
    // Huge overviews retain sparse sampling to bound the work and I/O.
    const bool box = tile.stepX * tile.stepY <= MaxBoxSamples;
    const auto taps = [box](qint64 step, int span) {
        return box ? span : qMin(span, step <= 64 ? 2 : 1);
    };
    const bool gray = frames.front().format == Format::Gray;
    Columns xs;
    for (int x = 0; x < columns; ++x) {
        const auto start = x0 + x * tile.stepX;
        xs.counts[x] = taps(tile.stepX, int(qMin(tile.stepX, width - start)));
        for (int n = 0; n < xs.counts[x]; ++n) {
            xs.positions[xs.size] = tap(start, tile.stepX, width, n, xs.counts[x]);
            xs.cells[xs.size++] = x;
        }
    }

    std::array<char, ReadBytes> buffer;
    for (int y = 0; y < rows; ++y) {
        Line line{};
        const auto start = y0 + y * tile.stepY;
        const int tapsY = taps(tile.stepY, int(qMin(tile.stepY, height - start)));
        for (int n = 0; n < tapsY; ++n) {
            const qint64 row = tap(start, tile.stepY, height, n, tapsY);
            qint64 offset = 0;
            for (const auto &frame : frames) {
                if (!accumulate(page, frame, offset + row * frame.stride, xs, line, buffer, cancelled))
                    return {};
                offset += frame.bytes;
            }
        }
        auto *pixels = reinterpret_cast<QRgb *>(output.scanLine(y));
        for (int x = 0; x < columns; ++x) {
            const int count = xs.counts[x] * tapsY;
            const auto toDisplay = [count](int sum) { return (sum + (257 * count) / 2) / (257 * count); };
            const int red = toDisplay(line[x][0]);
            pixels[x] = gray ? qRgb(red, red, red) : qRgb(red, toDisplay(line[x][1]), toDisplay(line[x][2]));
        }
    }
    return output;
}

} // namespace NanoScanStudio::ImageDisplay
