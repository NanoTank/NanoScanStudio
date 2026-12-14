// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagetile.h"

#include "pagesamples.h"

#include <QTransform>
#include <array>
#include <span>

namespace NanoScanStudio::ImageDisplay {
namespace {

using namespace PageSamples;
using Capture::Format;
using Capture::Frame;

constexpr int ReadBytes = 32 * 1024;
constexpr int MaxSampleGap = 256;

qint64 tap(qint64 start, qint64 span, int index, int count)
{
    // Midpoints of one or two subintervals, including partial cells at the edge.
    return start + ((2 * index + 1) * span) / (2 * count);
}

struct SampleAxis
{
    qint64 origin;
    qint64 step;
    int limit;
    int count;
    bool reverse;

    std::pair<qint64, int> cell(int index) const
    {
        const auto start = origin + (reverse ? count - 1 - index : index) * step;
        const int span = int(qMin(step, limit - start));
        return {reverse ? limit - start - span : start, span};
    }
};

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
    const int displayScale = 65535 / ((1 << frame.depth) - 1);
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
                line[columns.cells[i]][plane + c] += int(nativeSample(data, frame, order, columns.positions[i], c)) * displayScale;
        }
        first = next;
    }
    return true;
}

} // namespace

QImage renderTile(const Capture::Page &page, const Tile &tile, const std::atomic_bool &cancelled, int clockwiseTurns)
{
    const auto &frames = page.image().frames;
    const bool swapped = clockwiseTurns % 2;
    const int rawWidth = frames.front().width;
    const int rawHeight = int(frames.front().height());
    const int width = swapped ? rawHeight : rawWidth;
    const int height = swapped ? rawWidth : rawHeight;
    if (tile.column < 0 || tile.row < 0 || tile.stepX <= 0 || tile.stepY <= 0
        || tile.stepX > width || tile.stepY > height
        || tile.column > (width - 1) / tile.stepX / TilePixels
        || tile.row > (height - 1) / tile.stepY / TilePixels)
        return {};

    const qint64 x0 = tile.column * tile.stepX * TilePixels;
    const qint64 y0 = tile.row * tile.stepY * TilePixels;
    const int columns = int(qMin(qint64(TilePixels), (width - 1 - x0) / tile.stepX + 1));
    const int rows = int(qMin(qint64(TilePixels), (height - 1 - y0) / tile.stepY + 1));
    // Sample in original file order, then rotate the bounded tile orthogonally.
    // The reversed axes account for a partial cell at the far raster edge.
    const SampleAxis xAxis{swapped ? y0 : x0, swapped ? tile.stepY : tile.stepX,
                           rawWidth, swapped ? rows : columns, clockwiseTurns == 2 || clockwiseTurns == 3};
    const SampleAxis yAxis{swapped ? x0 : y0, swapped ? tile.stepX : tile.stepY,
                           rawHeight, swapped ? columns : rows, clockwiseTurns == 1 || clockwiseTurns == 2};
    QImage output(xAxis.count, yAxis.count, QImage::Format_RGB32);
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
    for (int x = 0; x < xAxis.count; ++x) {
        const auto [start, span] = xAxis.cell(x);
        xs.counts[x] = taps(xAxis.step, span);
        for (int n = 0; n < xs.counts[x]; ++n) {
            xs.positions[xs.size] = tap(start, span, n, xs.counts[x]);
            xs.cells[xs.size++] = x;
        }
    }

    std::array<char, ReadBytes> buffer;
    for (int y = 0; y < yAxis.count; ++y) {
        Line line{};
        const auto [start, span] = yAxis.cell(y);
        const int tapsY = taps(yAxis.step, span);
        for (int n = 0; n < tapsY; ++n) {
            const qint64 row = tap(start, span, n, tapsY);
            qint64 offset = 0;
            for (const auto &frame : frames) {
                if (!accumulate(page, frame, offset + row * frame.stride, xs, line, buffer, cancelled))
                    return {};
                offset += frame.bytes;
            }
        }
        auto *pixels = reinterpret_cast<QRgb *>(output.scanLine(y));
        for (int x = 0; x < xAxis.count; ++x) {
            const int count = xs.counts[x] * tapsY;
            const auto toDisplay = [count](int sum) { return (sum + (257 * count) / 2) / (257 * count); };
            const int red = toDisplay(line[x][0]);
            pixels[x] = gray ? qRgb(red, red, red) : qRgb(red, toDisplay(line[x][1]), toDisplay(line[x][2]));
        }
    }
    return clockwiseTurns ? output.transformed(QTransform().rotate(clockwiseTurns * 90)) : output;
}

} // namespace NanoScanStudio::ImageDisplay
