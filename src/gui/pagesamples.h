// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <QtEndian>

namespace NanoScanStudio::PageSamples {

inline int channels(const Capture::Frame &frame)
{
    return frame.format == Capture::Format::Rgb ? 3 : 1;
}

// Byte-interleaved bit groups at depth 1, sample-interleaved pixels otherwise.
inline qint64 byteOffset(const Capture::Frame &frame, qint64 x)
{
    return channels(frame) * (frame.depth == 1 ? x / 8 : x * (frame.depth / 8));
}

inline unsigned nativeSample(const uchar *data, const Capture::Frame &frame, Capture::ByteOrder order,
                             qint64 x, int channel)
{
    if (frame.depth == 1) {
        const bool set = data[channel] & (0x80 >> (x % 8));
        // SANE's grayscale bit polarity is the inverse of packed/planar RGB.
        return set != (frame.format == Capture::Format::Gray);
    }
    if (frame.depth == 8)
        return data[channel];
    const auto *word = data + 2 * channel;
    return order == Capture::ByteOrder::LittleEndian
        ? qFromLittleEndian<quint16>(word) : qFromBigEndian<quint16>(word);
}

inline bool readExactly(const Capture::Page &page, qint64 offset, std::span<char> buffer)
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

} // namespace NanoScanStudio::PageSamples
