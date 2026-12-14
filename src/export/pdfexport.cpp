// SPDX-License-Identifier: GPL-3.0-or-later
#include "pdfexport.h"

#include "exportio.h"

#include <cmath>
#include <limits>
#include <utility>
#include <zlib.h>

namespace NanoScanStudio::PdfExport {
namespace {

using ImageExport::Detail::Rows;
using ImageExport::Error;
using ImageExport::Status;

constexpr double MaxPagePoints = 14400;
constexpr double MaxUserUnit = 75000;

struct Dimensions
{
    double width;
    double height;
    double userUnit;
};

auto resolution(const Capture::Image &image)
{
    const auto active = image.startedGeometry.value_or(Capture::Geometry{});
    return std::pair{active.xDpi ? active.xDpi : image.geometry.xDpi,
                     active.yDpi ? active.yDpi : image.geometry.yDpi};
}

Dimensions dimensions(const Capture::Page &page, double missingDpi)
{
    const auto &image = page.image();
    const auto &frame = image.frames.front();
    const auto [xDpi, yDpi] = resolution(image);
    const double width = frame.width * 72.0 / xDpi.value_or(missingDpi);
    const double height = frame.height() * 72.0 / yDpi.value_or(missingDpi);
    const double unit = qMax(1.0, std::ceil(qMax(width, height) / MaxPagePoints));
    return {width / unit, height / unit, unit};
}

QByteArray number(double value)
{
    // PDF numbers have no exponent notation.
    auto text = QByteArray::number(value, 'f', 12);
    while (text.endsWith('0'))
        text.chop(1);
    if (text.endsWith('.'))
        text.chop(1);
    return text;
}

class PdfFile
{
public:
    explicit PdfFile(QFile &file) : m_file(file) {}

    bool good() const { return m_good; }
    qint64 position() const { return m_file.pos(); }
    int next() const { return int(m_offsets.size()); }

    void write(QByteArrayView bytes)
    {
        if (m_good && m_file.write(bytes.data(), bytes.size()) != bytes.size())
            m_good = false;
    }

    void begin(int id)
    {
        if (id == next())
            m_offsets.append(0);
        m_offsets[id] = position();
        write(QByteArray::number(id) + " 0 obj\n");
    }

    void object(int id, QByteArrayView value)
    {
        begin(id);
        write(value);
        write("\nendobj\n");
    }

    void stream(int id, const QByteArray &fields, QByteArrayView bytes)
    {
        begin(id);
        write("<< " + fields + " /Length " + QByteArray::number(bytes.size()) + " >>\nstream\n");
        write(bytes);
        endStream();
    }

    void endStream() { write("\nendstream\nendobj\n"); }

    void finish()
    {
        const auto start = position();
        begin(next());
        write("<< /Type /XRef /Size " + QByteArray::number(m_offsets.size())
            + " /Root 1 0 R /W [1 8 2] /Length " + QByteArray::number(m_offsets.size() * 11) + " >>\nstream\n");
        // 64-bit offsets avoid the classic xref table's 10-digit file size limit.
        constexpr int EntrySize = 11;
        std::array<char, EntrySize * 256> table;
        int used = 0;
        for (qsizetype i = 0; i < m_offsets.size(); ++i) {
            auto *entry = table.data() + used;
            entry[0] = i == 0 ? 0 : 1;
            qToBigEndian<quint64>(m_offsets.at(i), entry + 1);
            qToBigEndian<quint16>(i == 0 ? 65535 : 0, entry + 9);
            used += EntrySize;
            if (used == int(table.size())) {
                write(QByteArrayView(table.data(), used));
                used = 0;
            }
        }
        write(QByteArrayView(table.data(), used));
        endStream();
        write("startxref\n" + QByteArray::number(start) + "\n%%EOF\n");
    }

private:
    QFile &m_file;
    QList<qint64> m_offsets{0, 0, 0}; // Free entry, catalog and page tree.
    bool m_good = true;
};

class Deflate
{
public:
    Deflate() : m_initialized(deflateInit(&m_stream, Z_DEFAULT_COMPRESSION) == Z_OK) {}
    ~Deflate()
    {
        if (m_initialized)
            deflateEnd(&m_stream);
    }

    Error run(PdfFile &pdf, uchar *data, qint64 size, int flush)
    {
        if (!m_initialized)
            return Error::Encode;
        m_stream.next_in = data;
        m_stream.avail_in = uInt(size);
        int result;
        do {
            m_stream.next_out = m_output.data();
            m_stream.avail_out = m_output.size();
            result = deflate(&m_stream, flush);
            if (result != Z_OK && result != Z_STREAM_END)
                return Error::Encode;
            pdf.write(QByteArrayView(reinterpret_cast<const char *>(m_output.data()), m_output.size() - m_stream.avail_out));
            if (!pdf.good())
                return Error::Destination;
        } while (m_stream.avail_in || (flush == Z_FINISH && result != Z_STREAM_END));
        return Error::None;
    }

private:
    z_stream m_stream{};
    bool m_initialized;
    std::array<Bytef, 64 * 1024> m_output;
};

Error writeLossless(PdfFile &pdf, Rows &rows)
{
    Deflate stream;
    for (int y = 0; y < rows.height(); ++y) {
        if (const auto error = rows.read(y, Capture::ByteOrder::BigEndian); error != Error::None)
            return error;
        if (const auto error = stream.run(pdf, rows.data(), rows.size(), Z_NO_FLUSH); error != Error::None)
            return error;
        rows.written(y);
    }
    return stream.run(pdf, nullptr, 0, Z_FINISH);
}

QByteArray reference(int id)
{
    return QByteArray::number(id) + " 0 R";
}

QByteArray drawing(const QByteArray &w, const QByteArray &h, int turns)
{
    QByteArray matrix;
    switch (turns) {
    case 1: matrix = "0 -" + w + ' ' + h + " 0 0 " + w; break;
    case 2: matrix = "-" + w + " 0 0 -" + h + ' ' + w + ' ' + h; break;
    case 3: matrix = "0 " + w + " -" + h + " 0 " + h + " 0"; break;
    default: matrix = w + " 0 0 " + h + " 0 0"; break;
    }
    return "q\n" + matrix + " cm\n/Scan Do\nQ\n";
}

Error writePdf(QFile &file, Status &status, const QList<Page> &pages, const Options &options)
{
    qint64 totalRows = 0;
    for (const auto &page : pages)
        totalRows += page.source->image().frames.front().height();

    PdfFile pdf(file);
    pdf.write("%PDF-1.7\n%\xe2\xe3\xcf\xd3\n");
    pdf.object(1, "<< /Type /Catalog /Pages 2 0 R >>");
    QByteArray kids;
    qint64 completed = 0;
    for (const auto &page : pages) {
        const auto &source = *page.source;
        const auto &frame = source.image().frames.front();
        const int depth = options.jpeg ? 8 : frame.depth;
        const QByteArrayView profile = options.keepProfile ? QByteArrayView(source.iccProfile()) : QByteArrayView();
        Rows rows(source, depth, status, completed, totalRows);
        const QByteArray device = rows.channels() == 1 ? "/DeviceGray" : "/DeviceRGB";
        const int image = pdf.next();
        const QByteArray color = profile.isEmpty() ? device : "[/ICCBased " + reference(image + 2) + ']';
        pdf.begin(image);
        pdf.write("<< /Type /XObject /Subtype /Image /Width " + QByteArray::number(rows.width())
            + " /Height " + QByteArray::number(rows.height()) + " /BitsPerComponent " + QByteArray::number(depth)
            + " /ColorSpace " + color + " /Interpolate false /Length " + reference(image + 1)
            + (options.jpeg ? " /Filter /DCTDecode" : " /Filter /FlateDecode") + " >>\nstream\n");
        if (!pdf.good())
            return Error::Destination;
        const auto beginning = pdf.position();
        const auto result = options.jpeg
            ? ImageExport::Detail::writeJpeg(file, rows, options.jpegQuality, {}, {}) : writeLossless(pdf, rows);
        if (result != Error::None)
            return result;
        const auto length = pdf.position() - beginning;
        pdf.endStream();
        pdf.object(image + 1, QByteArray::number(length));
        if (!profile.isEmpty())
            pdf.stream(image + 2, "/N " + QByteArray::number(rows.channels()) + " /Alternate " + device, profile);

        const auto size = dimensions(source, options.missingDpi.value_or(0));
        const auto w = number(size.width);
        const auto h = number(size.height);
        const auto media = page.clockwiseTurns % 2 ? h + ' ' + w : w + ' ' + h;
        const int contents = pdf.next();
        pdf.stream(contents, {}, drawing(w, h, page.clockwiseTurns));
        const int id = pdf.next();
        pdf.object(id, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + media + "] /UserUnit "
            + number(size.userUnit) + " /Resources << /XObject << /Scan " + reference(image) + " >> >> /Contents "
            + reference(contents) + " >>");
        kids += reference(id) + ' ';
        if (!pdf.good())
            return Error::Destination;
        completed += rows.height();
    }
    pdf.object(2, "<< /Type /Pages /Count " + QByteArray::number(pages.size()) + " /Kids [" + kids + "] >>");
    pdf.finish();
    return pdf.good() ? Error::None : Error::Destination;
}

} // namespace

Plan plan(const QList<Page> &pages, const Options &options)
{
    Plan result;
    if (pages.isEmpty() || pages.size() > (std::numeric_limits<int>::max() - 3) / 5
        || (options.jpeg && (options.jpegQuality < 1 || options.jpegQuality > 100))
        || (options.missingDpi && (!std::isfinite(*options.missingDpi) || *options.missingDpi <= 0))) {
        result.error = Error::InvalidOptions;
        return result;
    }
    for (const auto &page : pages) {
        if (!page.source || page.clockwiseTurns < 0 || page.clockwiseTurns > 3) {
            result.error = Error::InvalidOptions;
            return result;
        }
        const auto &image = page.source->image();
        const auto &frame = image.frames.front();
        const auto channels = frame.format == Capture::Format::Gray ? 1 : 3;
        const auto depth = options.jpeg ? 8 : frame.depth;
        if (options.jpeg) {
            result.reducedPages += frame.depth == 16;
            result.expandedPages += frame.depth == 1;
        }
        if (ImageExport::Detail::rowBytes(frame.width, channels, depth) > ImageExport::Detail::MaxRowBytes
            || (options.jpeg && !ImageExport::Detail::jpegDimensionsFit(frame.width, frame.height()))) {
            result.error = Error::SizeLimit;
            return result;
        }
        const auto [xDpi, yDpi] = resolution(image);
        const bool missing = !xDpi || !yDpi;
        result.missingDpiPages += missing;
        if (!missing || options.missingDpi) {
            const auto size = dimensions(*page.source, options.missingDpi.value_or(0));
            if (size.userUnit > MaxUserUnit || size.width < 1e-12 || size.height < 1e-12) {
                result.error = Error::SizeLimit;
                return result;
            }
        }
    }
    if (result.missingDpiPages && !options.missingDpi)
        result.error = Error::InvalidOptions;
    return result;
}

ImageExport::Task start(QList<Page> pages, Options options, ImageExport::Destination destination)
{
    const auto settings = plan(pages, options);
    return ImageExport::Detail::startAtomic(std::move(destination), settings.error,
        [pages = std::move(pages), options](QFile &output, Status &status) {
            return writePdf(output, status, pages, options);
        });
}

} // namespace NanoScanStudio::PdfExport
