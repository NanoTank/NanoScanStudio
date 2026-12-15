// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pagesamples.h"

namespace NanoScanStudio::MultiScan::Detail {

class SampleWindow
{
public:
    static constexpr int MaxPixels = 4096;

    explicit SampleWindow(const Capture::Page &page) : m_page(page)
    {
        qint64 offset = 0;
        for (const auto &frame : page.image().frames) {
            const int plane = m_page.image().frames.size() == 1 ? 0
                : int(frame.format) - int(Capture::Format::Red);
            m_frames[plane] = &frame;
            m_offsets[plane] = offset;
            offset += frame.bytes;
        }
    }

    // One bounded span in packed, native-endian RGB16 or Gray16.
    bool read(int x, int y, int count, quint16 *output) const
    {
        const auto &image = m_page.image();
        const int planes = int(image.frames.size());
        const int channels = m_frames[0]->format == Capture::Format::Gray ? 1 : 3;
        std::array<uchar, MaxPixels * 6 + 3> buffer;
        for (int plane = 0; plane < planes; ++plane) {
            const auto &frame = *m_frames[plane];
            const int components = PageSamples::channels(frame);
            const int skip = frame.depth == 1 ? x % 8 : 0;
            const auto offset = m_offsets[plane] + qint64(y) * frame.stride + PageSamples::byteOffset(frame, x);
            const auto size = PageSamples::byteOffset(frame, count + skip + (frame.depth == 1 ? 7 : 0));
            if (!PageSamples::readExactly(m_page, offset,
                                          {reinterpret_cast<char *>(buffer.data()), size_t(size)}))
                return false;
            const unsigned scale = frame.depth == 16 ? 1 : frame.depth == 8 ? 257 : 65535;
            for (int i = 0; i < count; ++i) {
                const auto *source = buffer.data() + PageSamples::byteOffset(frame, i + skip);
                for (int c = 0; c < components; ++c)
                    output[i * channels + plane + c] = scale
                        * PageSamples::nativeSample(source, frame, image.byteOrder, i + skip, c);
            }
        }
        return true;
    }

private:
    const Capture::Page &m_page;
    std::array<const Capture::Frame *, 3> m_frames{};
    std::array<qint64, 3> m_offsets{};
};

inline int channels(const Capture::Page &page)
{
    return page.image().frames.front().format == Capture::Format::Gray ? 1 : 3;
}

} // namespace NanoScanStudio::MultiScan::Detail
