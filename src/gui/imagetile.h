// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHashFunctions>
#include <QImage>

#include <atomic>

namespace NanoScanStudio::Capture { class Page; }

namespace NanoScanStudio::ImageDisplay {

inline constexpr int TilePixels = 256;

struct Tile
{
    int column;
    int row;
    qint64 stepX;
    qint64 stepY;
    bool operator==(const Tile &) const = default;
};

inline size_t qHash(const Tile &tile, size_t seed = 0)
{
    return qHashMulti(seed, tile.column, tile.row, tile.stepX, tile.stepY);
}

QImage renderTile(const Capture::Page &page, const Tile &tile, const std::atomic_bool &cancelled, int clockwiseTurns = 0);

} // namespace NanoScanStudio::ImageDisplay
