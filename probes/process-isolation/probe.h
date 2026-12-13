// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QtEndian>

#include <array>
#include <sys/resource.h>

namespace NanoScanStudio {

constexpr qsizetype BlockBytes = 256 * 1024;
constexpr qint64 MiB = 1024 * 1024;
constexpr qsizetype LineLimit = 64;
constexpr qint64 FileProgressBytes = 8 * MiB;
using Block = std::array<char, BlockBytes>;

enum class Mode { Pipe, Socket, File, FileShort, Cancel, Block, Crash, OwnerExit };

inline Block makeBlock()
{
    Block block;
    for (qsizetype sample = 0; sample < BlockBytes / 2; ++sample) {
        qToLittleEndian<quint16>(static_cast<quint16>(sample * 251 + 19), block.data() + sample * 2);
    }
    return block;
}

inline void stamp(Block& block, qint64 offset)
{
    qToLittleEndian<quint64>(static_cast<quint64>(offset / BlockBytes), block.data());
}

inline long peakKiB()
{
    rusage usage{};
    return getrusage(RUSAGE_SELF, &usage) == 0 ? usage.ru_maxrss : -1;
}

} // namespace NanoScanStudio
