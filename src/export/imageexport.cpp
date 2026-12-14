// SPDX-License-Identifier: GPL-3.0-or-later
#include "imageexport.h"

#include "pagesamples.h"

#include <QFileInfo>
#include <QPromise>
#include <QTemporaryFile>
#include <QThreadPool>

#include <cerrno>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <limits>
#include <new>
#include <utility>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <jpeglib.h>
#include <png.h>
#include <tiffio.h>

namespace NanoScanStudio::ImageExport {
namespace {

using Capture::ByteOrder;
using namespace Qt::StringLiterals;

constexpr int ChunkPixels = 4096; // Aligned to the source's 1-bit groups.
constexpr int MaxRowBytes = 16 * 1024 * 1024;
constexpr int StripBytes = 1024 * 1024;
constexpr qint64 MaxStrips = 1024 * 1024;

qint64 rowBytes(int width, int channels, int depth)
{
    return (qint64(width) * channels * depth + 7) / 8;
}

int rowsPerStrip(qint64 bytes)
{
    return int(qMax(1LL, StripBytes / bytes));
}

bool hasPairedResolution(const Capture::Geometry &geometry, double unitsPerDpi, double maximum)
{
    const auto fits = [=](std::optional<double> dpi) {
        const auto value = std::round(dpi.value_or(0) * unitsPerDpi);
        return value >= 1 && value <= maximum;
    };
    return fits(geometry.xDpi) && fits(geometry.yDpi);
}

constexpr double PixelsPerMetrePerDpi = 1.0 / 0.0254;

bool pairedResolution(const Capture::Geometry &geometry, Format format)
{
    return format == Format::Png
        ? hasPairedResolution(geometry, PixelsPerMetrePerDpi, PNG_UINT_31_MAX)
        : hasPairedResolution(geometry, 1, std::numeric_limits<UINT16>::max());
}

class Rows
{
public:
    Rows(const Capture::Page &page, int depth, Status &status)
        : m_page(page), m_status(status), m_depth(depth),
          m_row(rowBytes(width(), channels(), depth), Qt::Uninitialized)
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
        const auto progress = int((qint64(y) + 1) * 999 / height());
        if (progress != m_status.progress.load(std::memory_order_relaxed))
            m_status.progress.store(progress, std::memory_order_relaxed);
    }

private:
    const Capture::Page &m_page;
    Status &m_status;
    int m_depth;
    QByteArray m_row;
    std::array<const Capture::Frame *, 3> m_frames{};
    std::array<qint64, 3> m_offsets{};
    std::array<char, ChunkPixels * 6> m_buffer;
};

struct PngWriter
{
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr,
        [](png_structp p, png_const_charp) { png_longjmp(p, 1); },
        [](png_structp p, png_const_charp) { png_longjmp(p, 1); });
    png_infop info = nullptr;

    ~PngWriter() { png_destroy_write_struct(&png, &info); }
};

Error writePng(QFile &file, Rows &rows, int depth, const Options &options,
               const Capture::Geometry &geometry, const QByteArray &profile)
{
    const auto writer = std::make_unique<PngWriter>();
    const auto png = writer->png;
    if (!png || setjmp(png_jmpbuf(png)))
        return Error::Encode;
    auto info = png_create_info_struct(png);
    if (!info)
        return Error::Encode;
    writer->info = info;
    png_set_write_fn(png, &file, [](png_structp p, png_bytep buffer, png_size_t size) {
        auto &out = *static_cast<QFile *>(png_get_io_ptr(p));
        if (out.write(reinterpret_cast<const char *>(buffer), qint64(size)) != qint64(size))
            png_error(p, "write failed");
    }, nullptr);
    png_set_user_limits(png, PNG_UINT_31_MAX, PNG_UINT_31_MAX);
    png_set_IHDR(png, info, rows.width(), rows.height(), depth,
                 rows.channels() == 1 ? PNG_COLOR_TYPE_GRAY : PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_compression_level(png, options.pngCompression);
    if (pairedResolution(geometry, Format::Png))
        png_set_pHYs(png, info, std::lround(*geometry.xDpi * PixelsPerMetrePerDpi),
                     std::lround(*geometry.yDpi * PixelsPerMetrePerDpi), PNG_RESOLUTION_METER);
    if (!profile.isEmpty())
        png_set_iCCP(png, info, "ICC", PNG_COMPRESSION_TYPE_BASE,
                     reinterpret_cast<png_const_bytep>(profile.constData()), profile.size());
    png_write_info(png, info);
    for (int y = 0; y < rows.height(); ++y) {
        if (const auto error = rows.read(y, ByteOrder::BigEndian); error != Error::None)
            return error;
        png_write_row(png, rows.data());
        rows.written(y);
    }
    png_write_end(png, info);
    return Error::None;
}

Error writeTiff(QFile &file, Rows &rows, int depth, const Options &options,
                const Capture::Geometry &geometry, const QByteArray &profile)
{
    bool failed = false;
    const auto reportError = [](TIFF *, void *data, const char *, const char *, va_list) {
        *static_cast<bool *>(data) = true;
        return 1;
    };
    const auto ignoreWarning = [](TIFF *, void *, const char *, const char *, va_list) { return 1; };
    const std::unique_ptr<TIFFOpenOptions, decltype(&TIFFOpenOptionsFree)>
        settings(TIFFOpenOptionsAlloc(), TIFFOpenOptionsFree);
    if (!settings)
        return Error::Encode;
    TIFFOpenOptionsSetMaxSingleMemAlloc(settings.get(), 2 * MaxRowBytes);
    TIFFOpenOptionsSetErrorHandlerExtR(settings.get(), reportError, &failed);
    TIFFOpenOptionsSetWarningHandlerExtR(settings.get(), ignoreWarning, nullptr);

    // Leave room for deflate overhead and strip tables in classic TIFF.
    constexpr qint64 ClassicTiffLimit = 3500LL * 1024 * 1024;
    const auto mode = rows.size() * rows.height() >= ClassicTiffLimit ? "w8" : "w";
    std::unique_ptr<TIFF, decltype(&TIFFCleanup)> tiff(
        TIFFFdOpenExt(file.handle(), "export", mode, settings.get()), TIFFCleanup);
    if (!tiff)
        return Error::Encode;
    const auto tif = tiff.get();
    const auto compression = options.tiffCompressed ? COMPRESSION_ADOBE_DEFLATE : COMPRESSION_NONE;
    const bool resolution = geometry.xDpi && geometry.yDpi;
    if (!TIFFSetField(tif, TIFFTAG_IMAGEWIDTH, rows.width())
        || !TIFFSetField(tif, TIFFTAG_IMAGELENGTH, rows.height())
        || !TIFFSetField(tif, TIFFTAG_SAMPLESPERPIXEL, rows.channels())
        || !TIFFSetField(tif, TIFFTAG_BITSPERSAMPLE, depth)
        || !TIFFSetField(tif, TIFFTAG_PHOTOMETRIC, rows.channels() == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB)
        || !TIFFSetField(tif, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG)
        || !TIFFSetField(tif, TIFFTAG_ROWSPERSTRIP, rowsPerStrip(rows.size()))
        || !TIFFSetField(tif, TIFFTAG_COMPRESSION, compression)
        || (!profile.isEmpty()
            && !TIFFSetField(tif, TIFFTAG_ICCPROFILE, uint32_t(profile.size()), profile.constData()))
        || (resolution && (!TIFFSetField(tif, TIFFTAG_RESOLUTIONUNIT, RESUNIT_INCH)
            || !TIFFSetField(tif, TIFFTAG_XRESOLUTION, *geometry.xDpi)
            || !TIFFSetField(tif, TIFFTAG_YRESOLUTION, *geometry.yDpi))))
        return Error::Encode;
    for (int y = 0; y < rows.height(); ++y) {
        if (const auto error = rows.read(y, Capture::byteOrder(16)); error != Error::None)
            return error;
        if (TIFFWriteScanline(tif, rows.data(), y, 0) < 0 || failed)
            return Error::Encode;
        rows.written(y);
    }
    if (!TIFFWriteDirectory(tif) || !TIFFFlush(tif))
        return Error::Encode;
    tiff.reset();
    return failed ? Error::Encode : Error::None;
}

struct JpegWriter
{
    struct ErrorManager
    {
        jpeg_error_mgr base;
        jmp_buf jump;
    } errors;
    jpeg_compress_struct jpeg{};
    ~JpegWriter() { jpeg_destroy_compress(&jpeg); }
};

Error writeJpeg(QFile &file, Rows &rows, const Options &options, const Capture::Geometry &geometry,
                const QByteArray &profile)
{
    const int fd = ::dup(file.handle());
    if (fd < 0)
        return Error::Destination;
    const auto closeFile = [](FILE *stream) { std::fclose(stream); };
    std::unique_ptr<FILE, decltype(closeFile)> output(::fdopen(fd, "wb"), closeFile);
    if (!output) {
        ::close(fd);
        return Error::Destination;
    }
    // Keep codec state off the stack whose automatic variables are subject to longjmp.
    const auto writer = std::make_unique<JpegWriter>();
    auto *jpeg = &writer->jpeg;
    jpeg->err = jpeg_std_error(&writer->errors.base);
    jpeg->err->error_exit = [](j_common_ptr codec) {
        longjmp(reinterpret_cast<JpegWriter::ErrorManager *>(codec->err)->jump, 1);
    };
    if (setjmp(writer->errors.jump))
        return Error::Encode;
    jpeg_create_compress(jpeg);
    jpeg_stdio_dest(jpeg, output.get());
    jpeg->image_width = rows.width();
    jpeg->image_height = rows.height();
    jpeg->input_components = rows.channels();
    jpeg->in_color_space = rows.channels() == 1 ? JCS_GRAYSCALE : JCS_RGB;
    jpeg_set_defaults(jpeg);
    for (int c = 0; c < jpeg->num_components; ++c) {
        jpeg->comp_info[c].h_samp_factor = 1;
        jpeg->comp_info[c].v_samp_factor = 1;
    }
    jpeg_set_quality(jpeg, options.jpegQuality, TRUE);
    if (pairedResolution(geometry, Format::Jpeg)) {
        jpeg->density_unit = 1;
        jpeg->X_density = std::lround(*geometry.xDpi);
        jpeg->Y_density = std::lround(*geometry.yDpi);
    }
    jpeg_start_compress(jpeg, TRUE);
    if (!profile.isEmpty())
        jpeg_write_icc_profile(jpeg, reinterpret_cast<const JOCTET *>(profile.constData()), profile.size());
    for (int y = 0; y < rows.height(); ++y) {
        if (const auto error = rows.read(y, ByteOrder::Unspecified); error != Error::None)
            return error;
        auto *line = rows.data();
        if (jpeg_write_scanlines(jpeg, &line, 1) != 1)
            return Error::Encode;
        rows.written(y);
    }
    jpeg_finish_compress(jpeg);
    return std::fclose(output.release()) == 0 ? Error::None : Error::Destination;
}

Error write(const Capture::Page &page, const Options &options, const Destination &destination, Status &status)
{
    const auto settings = plan(page, options);
    if (settings.error != Error::None)
        return settings.error;
    if (status.cancelled.load(std::memory_order_relaxed))
        return Error::Cancelled;
    const auto current = inspectDestination(destination.path);
    if (!current)
        return Error::Destination;
    if (current->existingFile != destination.existingFile)
        return Error::DestinationChanged;

    const auto folder = QFileInfo(destination.path).absolutePath();
    QTemporaryFile output(folder + "/.nanoscan-XXXXXX"_L1);
    if (!output.open())
        return Error::Destination;
    Rows rows(page, settings.outputDepth, status);
    const auto &geometry = page.image().geometry;
    const QByteArray profile = options.keepProfile ? page.iccProfile() : QByteArray();
    Error result = Error::Encode;
    switch (options.format) {
    case Format::Png: result = writePng(output, rows, settings.outputDepth, options, geometry, profile); break;
    case Format::Tiff: result = writeTiff(output, rows, settings.outputDepth, options, geometry, profile); break;
    case Format::Jpeg: result = writeJpeg(output, rows, options, geometry, profile); break;
    }
    if (result != Error::None)
        return result;
    if (status.cancelled.load(std::memory_order_relaxed))
        return Error::Cancelled;
    if (!output.flush() || ::fsync(output.handle()) != 0)
        return Error::Destination;
    const auto tempName = QFile::encodeName(output.fileName());
    if (tempName.isEmpty())
        return Error::Destination;
    if (destination.existingFile) {
        const auto latest = inspectDestination(destination.path);
        if (!latest || latest->existingFile != destination.existingFile)
            return Error::DestinationChanged;
    }
    const auto target = QFile::encodeName(destination.path);
    if (status.cancelled.load(std::memory_order_relaxed))
        return Error::Cancelled;
    const unsigned flags = destination.existingFile ? 0 : RENAME_NOREPLACE;
    if (::renameat2(AT_FDCWD, tempName.constData(), AT_FDCWD, target.constData(), flags) != 0)
        return errno == EEXIST ? Error::DestinationChanged : Error::Destination;
    output.setAutoRemove(false);
    status.progress.store(1000, std::memory_order_relaxed);
    return Error::None;
}

} // namespace

Plan plan(const Capture::Page &page, const Options &options)
{
    const auto &frame = page.image().frames.front();
    const bool gray = frame.format == Capture::Format::Gray;
    Plan result{Error::None, frame.depth, frame.depth, false};
    if (options.format < Format::Png || options.format > Format::Jpeg
        || options.depth < Depth::Native || options.depth > Depth::EightBit
        || (options.format == Format::Png && (options.pngCompression < 0 || options.pngCompression > 9))
        || (options.format == Format::Jpeg && (options.jpegQuality < 1 || options.jpegQuality > 100))) {
        result.error = Error::InvalidOptions;
        return result;
    }
    if (options.depth == Depth::EightBit || options.format == Format::Jpeg
        || (options.format == Format::Png && !gray && frame.depth == 1))
        result.outputDepth = 8;
    const auto bytes = rowBytes(frame.width, gray ? 1 : 3, result.outputDepth);
    if (bytes > MaxRowBytes
        || (options.format == Format::Jpeg && qMax(qint64(frame.width), frame.height()) > JPEG_MAX_DIMENSION)
        || (options.format == Format::Tiff && frame.height() > MaxStrips * rowsPerStrip(bytes)))
        result.error = Error::SizeLimit;
    const auto &geometry = page.image().geometry;
    result.omitsResolution = (geometry.xDpi || geometry.yDpi) && (options.format == Format::Tiff
        ? !geometry.xDpi || !geometry.yDpi : !pairedResolution(geometry, options.format));
    return result;
}

std::optional<Destination> inspectDestination(const QString &absolutePath)
{
    if (!absolutePath.startsWith(u'/') || absolutePath.endsWith(u'/') || absolutePath.contains(u'\0'))
        return {};
    struct stat info{};
    if (::lstat(QFile::encodeName(absolutePath).constData(), &info) == 0) {
        if (!S_ISREG(info.st_mode))
            return {};
        return Destination{absolutePath, std::array<quint64, 7>{quint64(info.st_dev), quint64(info.st_ino),
            quint64(info.st_size), quint64(info.st_mtim.tv_sec), quint64(info.st_mtim.tv_nsec),
            quint64(info.st_ctim.tv_sec), quint64(info.st_ctim.tv_nsec)}};
    }
    return errno == ENOENT ? std::optional(Destination{absolutePath, {}}) : std::nullopt;
}

Task start(Capture::PageRef page, Options options, Destination destination)
{
    auto status = std::make_shared<Status>();
    auto promise = std::make_shared<QPromise<Error>>();
    promise->start();
    auto result = promise->future();
    QThreadPool::globalInstance()->start([page = std::move(page), options, destination = std::move(destination),
                                        status, promise] {
        auto error = Error::InvalidOptions;
        try {
            if (page)
                error = write(*page, options, destination, *status);
        } catch (const std::bad_alloc &) {
            error = Error::SizeLimit;
        }
        promise->addResult(error);
        promise->finish();
    });
    return {std::move(result), std::move(status)};
}

} // namespace NanoScanStudio::ImageExport
