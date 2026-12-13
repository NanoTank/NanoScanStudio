// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagehistogram.h"

#include "pagesamples.h"

namespace NanoScanStudio::ImageHistogram {
namespace {

using Capture::Format;
using Capture::Frame;
using namespace PageSamples;

// Multiple of eight so every chunk starts on a bit-group boundary.
constexpr int ChunkPixels = 4096;
constexpr qsizetype ReadBytes = 64 * 1024;

class FrameReader
{
public:
    void setFrame(const Frame &frame, qint64 offset)
    {
        m_frame = &frame;
        m_offset = offset;
    }

    const Frame &frame() const { return *m_frame; }

    const uchar *read(const Capture::Page &page, qint64 y, qint64 x, int pixels)
    {
        const auto offset = y * m_frame->stride + byteOffset(*m_frame, x);
        const auto end = y * m_frame->stride + byteOffset(*m_frame, x + pixels + (m_frame->depth == 1 ? 7 : 0));
        if (offset < m_begin || end > m_end) {
            // Read ahead within this frame. Small rows share the same buffer.
            m_begin = offset;
            m_end = qMin(m_frame->bytes, offset + ReadBytes);
            if (!readExactly(page, m_offset + m_begin, std::span(m_buffer.data(), size_t(m_end - m_begin))))
                return nullptr;
        }
        return reinterpret_cast<const uchar *>(m_buffer.data()) + (offset - m_begin);
    }

private:
    const Frame *m_frame = nullptr;
    qint64 m_offset = 0;
    qint64 m_begin = 0;
    qint64 m_end = 0;
    std::array<char, ReadBytes> m_buffer;
};

} // namespace

Result calculate(const Capture::Page &page, const std::atomic_bool &cancelled)
{
    if (cancelled.load(std::memory_order_relaxed))
        return {};
    const auto &image = page.image();
    const auto &first = image.frames.front();
    const bool gray = first.format == Format::Gray;
    const bool packed = first.format == Format::Rgb;
    const int size = 1 << first.depth;
    const int brightnessScale = first.depth == 1 ? 255 : 1;
    auto histogram = std::make_shared<Histogram>();
    histogram->pixels = quint64(first.width) * first.height();
    histogram->depth = first.depth;
    auto &[red, green, blue, brightness, grayBins] = histogram->channels;
    if (gray) {
        grayBins.resize(size);
    } else {
        red.resize(size);
        green.resize(size);
        blue.resize(size);
        brightness.resize((size - 1) * brightnessScale + 1);
    }

    std::array<FrameReader, 3> readers;
    qint64 offset = 0;
    for (const auto &frame : image.frames) {
        const int channel = frame.format >= Format::Red ? int(frame.format) - int(Format::Red) : 0;
        readers[channel].setFrame(frame, offset);
        offset += frame.bytes;
    }

    const auto order = image.byteOrder;
    for (qint64 y = 0; y < first.height(); ++y) {
        for (qint64 x = 0; x < first.width; x += ChunkPixels) {
            if (cancelled.load(std::memory_order_relaxed))
                return {};
            const int count = int(qMin(qint64(first.width) - x, qint64(ChunkPixels)));
            const auto *primary = readers[0].read(page, y, x, count);
            if (!primary)
                return {};
            if (gray) {
                for (int i = 0; i < count; ++i)
                    ++grayBins[nativeSample(primary + byteOffset(first, i), first, order, i, 0)];
                continue;
            }

            const auto *second = packed ? primary : readers[1].read(page, y, x, count);
            const auto *third = packed ? primary : readers[2].read(page, y, x, count);
            if (!second || !third)
                return {};
            const auto &redFrame = readers[0].frame();
            const auto &greenFrame = packed ? redFrame : readers[1].frame();
            const auto &blueFrame = packed ? redFrame : readers[2].frame();
            for (int i = 0; i < count; ++i) {
                const auto at = byteOffset(redFrame, i);
                const auto r = nativeSample(primary + at, redFrame, order, i, 0);
                const auto g = nativeSample(second + at, greenFrame, order, i, packed ? 1 : 0);
                const auto b = nativeSample(third + at, blueFrame, order, i, packed ? 2 : 0);
                ++red[r];
                ++green[g];
                ++blue[b];
                const auto weighted = 2126 * r + 7152 * g + 722 * b;
                ++brightness[(weighted * brightnessScale + 5000) / 10000];
            }
        }
    }
    return cancelled.load(std::memory_order_relaxed) ? Result{} : histogram;
}

} // namespace NanoScanStudio::ImageHistogram
