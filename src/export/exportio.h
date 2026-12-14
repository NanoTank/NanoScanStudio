// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "imageexport.h"
#include "pagesamples.h"

#include <QFile>

#include <functional>

namespace NanoScanStudio::ImageExport::Detail {

using Capture::ByteOrder;

inline constexpr int ChunkPixels = 4096; // Aligned to the source's 1-bit groups.
inline constexpr int MaxRowBytes = 16 * 1024 * 1024;

inline qint64 rowBytes(int width, int channels, int depth)
{
    return (qint64(width) * channels * depth + 7) / 8;
}

class Rows
{
public:
    Rows(const Capture::Page &page, int depth, Status &status, qint64 completed = 0, qint64 total = 0)
        : m_page(page), m_status(status), m_depth(depth),
          m_row(rowBytes(width(), channels(), depth), Qt::Uninitialized),
          m_completed(completed), m_total(total > 0 ? total : height())
    {
        qint64 offset = 0;
        for (const auto &frame : page.image().frames) {
            const int c = frame.format >= Capture::Format::Red ? int(frame.format) - int(Capture::Format::Red) : 0;
            m_frames[c] = &frame;
            m_offsets[c] = offset;
            offset += frame.bytes;
        }
    }

    int width() const { return m_page.image().frames.front().width; }
    int height() const { return int(m_page.image().frames.front().height()); }
    int channels() const { return m_page.image().frames.front().format == Capture::Format::Gray ? 1 : 3; }
    uchar *data() { return reinterpret_cast<uchar *>(m_row.data()); }
    qint64 size() const { return m_row.size(); }

    Error read(int y, ByteOrder outputOrder)
    {
        const auto &image = m_page.image();
        const int inputDepth = image.frames.front().depth;
        const int planes = int(image.frames.size());
        const int samplesPerPlane = channels() / planes;
        if (m_depth == 1)
            m_row.fill(0);
        for (qint64 x = 0; x < width(); x += ChunkPixels) {
            if (m_status.cancelled.load(std::memory_order_relaxed))
                return Error::Cancelled;
            const auto count = int(qMin(qint64(ChunkPixels), width() - x));
            for (int plane = 0; plane < planes; ++plane) {
                const auto &frame = *m_frames[plane];
                const auto offset = m_offsets[plane] + qint64(y) * frame.stride + PageSamples::byteOffset(frame, x);
                const int sourceBytes = samplesPerPlane
                    * (inputDepth == 1 ? (count + 7) / 8 : count * (inputDepth / 8));
                if (planes == 1 && m_depth == inputDepth && (m_depth == 8 || (m_depth == 16 && outputOrder == image.byteOrder))) {
                    if (!PageSamples::readExactly(m_page, offset, std::span(m_row.data() + x * samplesPerPlane * (m_depth / 8),
                                                                            size_t(sourceBytes))))
                        return Error::SourceRead;
                    continue;
                }
                if (!PageSamples::readExactly(m_page, offset, std::span(m_buffer.data(), size_t(sourceBytes))))
                    return Error::SourceRead;
                for (int i = 0; i < count; ++i) {
                    const auto *source = reinterpret_cast<const uchar *>(m_buffer.data()) + PageSamples::byteOffset(frame, i);
                    for (int c = 0; c < samplesPerPlane; ++c) {
                        auto value = PageSamples::nativeSample(source, frame, image.byteOrder, i, c);
                        const auto index = (x + i) * channels() + plane + c;
                        if (m_depth == 1) {
                            data()[index / 8] |= value << (7 - index % 8);
                        } else if (m_depth == 16) {
                            auto *sample = data() + 2 * index;
                            if (outputOrder == ByteOrder::BigEndian)
                                qToBigEndian<quint16>(value, sample);
                            else
                                qToLittleEndian<quint16>(value, sample);
                        } else {
                            if (inputDepth == 16)
                                value = (value + 128) / 257;
                            else if (inputDepth == 1)
                                value *= 255;
                            data()[index] = uchar(value);
                        }
                    }
                }
            }
        }
        return Error::None;
    }

    void written(int y)
    {
        const auto progress = int(double(m_completed + y + 1) / m_total * 999);
        if (progress != m_status.progress.load(std::memory_order_relaxed))
            m_status.progress.store(progress, std::memory_order_relaxed);
    }

private:
    const Capture::Page &m_page;
    Status &m_status;
    int m_depth;
    QByteArray m_row;
    qint64 m_completed;
    qint64 m_total;
    std::array<const Capture::Frame *, 3> m_frames{};
    std::array<qint64, 3> m_offsets{};
    std::array<char, ChunkPixels * 6> m_buffer;
};

Error writeJpeg(QFile &file, Rows &rows, int quality, const Capture::Geometry &geometry, const QByteArray &profile);
bool jpegDimensionsFit(int width, qint64 height);

using Encoder = std::function<Error(QFile &, Status &)>;
Task startAtomic(Destination destination, Error preflight, Encoder encode);

} // namespace NanoScanStudio::ImageExport::Detail
