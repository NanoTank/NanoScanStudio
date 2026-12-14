// SPDX-License-Identifier: GPL-3.0-or-later
#include "imageexport.h"
#include "pdfexport.h"

#include <QColorSpace>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>
#include <QtEndian>
#include <QtTest>

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include <jpeglib.h>
#include <png.h>
#include <tiffio.h>

using namespace NanoScanStudio;
using namespace Qt::StringLiterals;

namespace {

using Capture::ByteOrder;
using Capture::Frame;
using Capture::Image;
using Layout = Capture::Format;
using ImageExport::Error;
using ImageExport::Format;
using ImageExport::Options;

constexpr int ReferenceWidth = 4103; // Cross a read chunk and leave partial 1-bit groups.
constexpr int ReferenceHeight = 3;

Capture::PageRef writePage(const Image &image, QByteArrayView data, const QByteArray &profile = {})
{
    Capture::Problem problem;
    const auto store = Capture::JobStore::create(problem);
    const auto job = store ? store->createJob(problem) : nullptr;
    auto writer = job ? Capture::Writer::open(job->target(), problem) : nullptr;
    if (!writer || data.isEmpty())
        return {};
    for (qint64 offset = 0; offset < image.bytes;) {
        const auto start = offset % data.size();
        const auto count = qMin(qMin(image.bytes - offset, data.size() - start), qint64(Capture::BlockBytes));
        if (writer->append(data.sliced(start, count)).error != Capture::Error::None)
            return {};
        offset += count;
    }
    if (writer->finish(image.bytes).error != Capture::Error::None)
        return {};
    writer.reset();
    return job->validate(Capture::encodeImage(image), profile).page;
}

unsigned sample(int depth, int x, int y, int c)
{
    if (depth == 1)
        return ((x >> c) + y + c) % 2;
    if (depth == 8)
        return (3 * x + 17 * y + 71 * c) % 256;
    return (3 * x + 17 * y + 71 * c) * 157 % 65534 + (x % 2);
}

Capture::PageRef referencePage(int depth, Layout layout, const QByteArray &profile = {},
                               Capture::Geometry geometry = {300.25, 599.75, {}})
{
    Image image{Capture::byteOrder(depth), geometry, {}};
    QByteArray data;
    const bool planar = layout == Layout::Red;
    const auto formats = planar ? std::vector{Layout::Blue, Layout::Red, Layout::Green} : std::vector{layout};
    for (const auto format : formats) {
        const int channels = format == Layout::Rgb ? 3 : 1;
        const int plane = planar ? int(format) - int(Layout::Red) : 0;
        Frame frame{format, ReferenceWidth, depth, 0, ReferenceHeight, format == formats.back()};
        frame.stride = int(frame.sampleBytesPerRow()) + 3 + plane;
        frame.bytes = frame.stride * ReferenceHeight;
        for (int y = 0; y < ReferenceHeight; ++y) {
            QByteArray row(frame.stride, char(0));
            std::fill(row.begin() + frame.sampleBytesPerRow(), row.end(), char(0xAD));
            for (int x = 0; x < ReferenceWidth; ++x) {
                for (int c = 0; c < channels; ++c) {
                    const auto value = sample(depth, x, y, plane + c);
                    if (depth == 1) {
                        row[(x / 8) * channels + c] |= (value ^ (format == Layout::Gray)) << (7 - x % 8);
                    } else if (depth == 8) {
                        row[x * channels + c] = char(value);
                    } else {
                        qToUnaligned(quint16(value), row.data() + 2 * (x * channels + c));
                    }
                }
            }
            data.append(row);
        }
        image.bytes += frame.bytes;
        image.frames.push_back(frame);
    }
    return writePage(image, data, profile);
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool put(const QString &path, QByteArrayView data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data.data(), data.size()) == data.size() && file.flush();
}

Error exportTo(const Capture::PageRef &page, Options options, const ImageExport::Destination &target)
{
    return ImageExport::start(page, options, target).result.result();
}

std::optional<QByteArray> qpdf(const QString &command, const QString &path, const QStringList &arguments)
{
    QProcess process;
    process.start(command, QStringList{path} + arguments);
    if (!process.waitForFinished(10000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return {};
    return process.readAllStandardOutput();
}

QJsonObject pdfObject(const QJsonObject &objects, const QJsonValue &reference)
{
    return objects.value("obj:"_L1 + reference.toString()).toObject();
}

std::optional<QByteArray> pdfStream(const QString &command, const QString &file,
                                   const QJsonValue &reference, bool raw = false)
{
    const auto id = reference.toString().section(u' ', 0, 0);
    return qpdf(command, file, {u"--show-object="_s + id,
                              raw ? u"--raw-stream-data"_s : u"--filtered-stream-data"_s});
}

void compareRow(QByteArrayView row, int y, int channels, int sourceDepth, int outputDepth, bool bigEndian)
{
    for (int x = 0; x < ReferenceWidth; ++x) {
        for (int c = 0; c < channels; ++c) {
            const auto index = x * channels + c;
            unsigned expected = sample(sourceDepth, x, y, c);
            unsigned value = 0;
            if (outputDepth == 1) {
                value = (uchar(row[index / 8]) >> (7 - index % 8)) & 1;
            } else if (outputDepth == 16) {
                value = bigEndian ? qFromBigEndian<quint16>(row.data() + index * 2)
                                  : qFromUnaligned<quint16>(row.data() + index * 2);
            } else {
                if (sourceDepth == 1)
                    expected *= 255;
                else if (sourceDepth == 16)
                    expected = (expected + 128) / 257;
                value = uchar(row[index]);
            }
            QCOMPARE(value, expected);
        }
    }
}

void verifyPng(const QString &path, int sourceDepth, int outputDepth, int channels, const QByteArray &profile)
{
    auto *file = std::fopen(QFile::encodeName(path).constData(), "rb");
    QVERIFY(file);
    const auto closeFile = qScopeGuard([&] { std::fclose(file); });
    auto png = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    QVERIFY(png);
    auto info = png_create_info_struct(png);
    const auto closePng = qScopeGuard([&] { png_destroy_read_struct(&png, &info, nullptr); });
    QVERIFY(info);
    QByteArray row;
    if (setjmp(png_jmpbuf(png)))
        QFAIL("Could not decode exported PNG");
    png_init_io(png, file);
    png_read_info(png, info);
    QCOMPARE(png_get_image_width(png, info), ReferenceWidth);
    QCOMPARE(png_get_image_height(png, info), ReferenceHeight);
    QCOMPARE(png_get_bit_depth(png, info), outputDepth);
    QCOMPARE(png_get_channels(png, info), channels);
    png_uint_32 x = 0, y = 0;
    int unit = 0;
    QVERIFY(png_get_pHYs(png, info, &x, &y, &unit));
    QCOMPARE(unit, PNG_RESOLUTION_METER);
    QVERIFY(std::abs(x * 0.0254 - 300.25) < 0.013);
    QVERIFY(std::abs(y * 0.0254 - 599.75) < 0.013);
    png_charp name = nullptr;
    png_bytep bytes = nullptr;
    png_uint_32 size = 0;
    int compression = 0;
    QCOMPARE(bool(png_get_iCCP(png, info, &name, &compression, &bytes, &size)), !profile.isEmpty());
    QCOMPARE(QByteArrayView(reinterpret_cast<const char *>(bytes), size), QByteArrayView(profile));
    row.resize(png_get_rowbytes(png, info));
    for (int line = 0; line < ReferenceHeight; ++line) {
        png_read_row(png, reinterpret_cast<uchar *>(row.data()), nullptr);
        compareRow(row, line, channels, sourceDepth, outputDepth, true);
    }
    png_read_end(png, info);
}

void verifyTiff(const QString &path, int depth, int channels, bool compressed, const QByteArray &profile)
{
    const std::unique_ptr<TIFF, decltype(&TIFFClose)> tiff(TIFFOpen(QFile::encodeName(path).constData(), "r"), TIFFClose);
    QVERIFY(tiff);
    const auto tif = tiff.get();
    uint32_t width = 0, height = 0, profileSize = 0;
    uint16_t bits = 0, samples = 0, compression = 0, unit = 0;
    float x = 0, y = 0;
    const char *profileData = nullptr;
    QVERIFY(TIFFGetField(tif, TIFFTAG_IMAGEWIDTH, &width));
    QVERIFY(TIFFGetField(tif, TIFFTAG_IMAGELENGTH, &height));
    QVERIFY(TIFFGetField(tif, TIFFTAG_BITSPERSAMPLE, &bits));
    QVERIFY(TIFFGetField(tif, TIFFTAG_SAMPLESPERPIXEL, &samples));
    QVERIFY(TIFFGetField(tif, TIFFTAG_COMPRESSION, &compression));
    QVERIFY(TIFFGetField(tif, TIFFTAG_RESOLUTIONUNIT, &unit));
    QVERIFY(TIFFGetField(tif, TIFFTAG_XRESOLUTION, &x));
    QVERIFY(TIFFGetField(tif, TIFFTAG_YRESOLUTION, &y));
    QCOMPARE(width, ReferenceWidth);
    QCOMPARE(height, ReferenceHeight);
    QCOMPARE(bits, depth);
    QCOMPARE(samples, channels);
    QCOMPARE(compression, compressed ? COMPRESSION_ADOBE_DEFLATE : COMPRESSION_NONE);
    QCOMPARE(unit, RESUNIT_INCH);
    QCOMPARE(x, 300.25f);
    QCOMPARE(y, 599.75f);
    QCOMPARE(bool(TIFFGetField(tif, TIFFTAG_ICCPROFILE, &profileSize, &profileData)), !profile.isEmpty());
    QCOMPARE(QByteArrayView(profileData, profileSize), QByteArrayView(profile));
    QByteArray row(TIFFScanlineSize(tif), Qt::Uninitialized);
    for (int line = 0; line < ReferenceHeight; ++line) {
        QCOMPARE(TIFFReadScanline(tif, row.data(), line, 0), 1);
        compareRow(row, line, channels, depth, depth, false);
    }
}

void readJpeg(const QString &path, const QByteArray &profile, int channels, int &quantizer, int expectedLevel)
{
    const auto bytes = contents(path);
    QVERIFY(!bytes.isEmpty());
    jpeg_decompress_struct jpeg{};
    jpeg_error_mgr errors;
    jpeg.err = jpeg_std_error(&errors);
    jpeg_create_decompress(&jpeg);
    const auto closeJpeg = qScopeGuard([&] { jpeg_destroy_decompress(&jpeg); });
    jpeg_mem_src(&jpeg, reinterpret_cast<const uchar *>(bytes.constData()), bytes.size());
    jpeg_save_markers(&jpeg, JPEG_APP0 + 2, 0xffff);
    QCOMPARE(jpeg_read_header(&jpeg, TRUE), JPEG_HEADER_OK);
    QCOMPARE(jpeg.data_precision, 8);
    QCOMPARE(jpeg.num_components, channels);
    QCOMPARE(jpeg.X_density, 300);
    QCOMPARE(jpeg.Y_density, 600);
    QCOMPARE(jpeg.density_unit, 1);
    for (int c = 0; c < jpeg.num_components; ++c) {
        QCOMPARE(jpeg.comp_info[c].h_samp_factor, 1);
        QCOMPARE(jpeg.comp_info[c].v_samp_factor, 1);
    }
    uchar *icc = nullptr;
    unsigned iccSize = 0;
    QCOMPARE(bool(jpeg_read_icc_profile(&jpeg, &icc, &iccSize)), !profile.isEmpty());
    const auto freeProfile = qScopeGuard([&] { std::free(icc); });
    QCOMPARE(QByteArrayView(reinterpret_cast<const char *>(icc), iccSize), QByteArrayView(profile));
    quantizer = jpeg.quant_tbl_ptrs[0]->quantval[0];
    QVERIFY(jpeg_start_decompress(&jpeg));
    QCOMPARE(jpeg.output_width, 32u);
    QCOMPARE(jpeg.output_height, 24u);
    QByteArray decoded(jpeg.output_width * jpeg.output_components, Qt::Uninitialized);
    while (jpeg.output_scanline < jpeg.output_height) {
        auto *row = reinterpret_cast<uchar *>(decoded.data());
        QCOMPARE(jpeg_read_scanlines(&jpeg, &row, 1), 1u);
        for (const char pixel : decoded)
            QVERIFY(qAbs(int(uchar(pixel)) - expectedLevel) <= 2);
    }
    QVERIFY(jpeg_finish_decompress(&jpeg));
}

qint64 residentAnonymous()
{
    QFile status(u"/proc/self/status"_s);
    if (!status.open(QIODevice::ReadOnly))
        return 0;
    for (const auto &line : status.readAll().split('\n'))
        if (line.startsWith("RssAnon:"))
            return line.mid(8).simplified().split(' ').constFirst().toLongLong() * 1024;
    return 0;
}

} // namespace

class TestImageExport : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_cache.isValid());
        qputenv("XDG_CACHE_HOME", QFile::encodeName(m_cache.path()));
    }

    void lossless_data()
    {
        QTest::addColumn<int>("layoutCode");
        QTest::addColumn<int>("depth");
        for (const auto layout : {Layout::Gray, Layout::Rgb, Layout::Red}) {
            for (const int depth : {1, 8, 16}) {
                const auto type = layout == Layout::Gray ? "gray" : layout == Layout::Rgb ? "packed" : "planar";
                const auto row = QByteArray(type) + '-' + QByteArray::number(depth);
                QTest::newRow(row) << int(layout) << depth;
            }
        }
    }

    void lossless()
    {
        QFETCH(int, layoutCode);
        QFETCH(int, depth);
        const auto layout = static_cast<Layout>(layoutCode);
        const int channels = layout == Layout::Gray ? 1 : 3;
        const auto profile = channels == 3 ? QColorSpace(QColorSpace::SRgb).iccProfile() : QByteArray();
        const auto page = referencePage(depth, layout, profile);
        QVERIFY(page);
        QTemporaryDir directory(m_cache.path() + u"/lossless-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto png = directory.filePath(u"result.png"_s);
        Options options;
        QCOMPARE(exportTo(page, options, {png, {}}), Error::None);
        verifyPng(png, depth, depth == 1 && channels == 3 ? 8 : depth, channels, profile);
        const auto tiff = directory.filePath(u"result.tiff"_s);
        options.format = Format::Tiff;
        for (const bool compressed : {false, true}) {
            options.tiffCompressed = compressed;
            QCOMPARE(exportTo(page, options, *ImageExport::inspectDestination(tiff)), Error::None);
            verifyTiff(tiff, depth, channels, compressed, profile);
        }
    }

    void explicitConversion()
    {
        const auto profile = QColorSpace(QColorSpace::SRgb).iccProfile();
        QVERIFY(!referencePage(8, Layout::Gray, profile));
        const auto page = referencePage(16, Layout::Red, profile);
        QVERIFY(page);
        QTemporaryDir directory(m_cache.path() + u"/conversion-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto fast = directory.filePath(u"fast.png"_s);
        const auto small = directory.filePath(u"small.png"_s);
        Options options;
        options.depth = ImageExport::Depth::EightBit;
        options.keepProfile = false;
        options.pngCompression = 0;
        QCOMPARE(exportTo(page, options, {fast, {}}), Error::None);
        verifyPng(fast, 16, 8, 3, {});
        options.pngCompression = 9;
        QCOMPARE(exportTo(page, options, {small, {}}), Error::None);
        verifyPng(small, 16, 8, 3, {});
        QVERIFY(QFileInfo(small).size() < QFileInfo(fast).size());

        const auto incomplete = referencePage(8, Layout::Rgb, {}, {300.0, {}, {}});
        QVERIFY(incomplete);
        for (const auto format : {Format::Png, Format::Tiff, Format::Jpeg}) {
            options.format = format;
            QVERIFY(ImageExport::plan(*incomplete, options).omitsResolution);
        }
    }

    void jpeg()
    {
        QTemporaryDir directory(m_cache.path() + u"/jpeg-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto profile = QColorSpace(QColorSpace::SRgb).iccProfile();
        const auto bytes = 32 * 24 * 6;
        QByteArray data(bytes, Qt::Uninitialized);
        for (int offset = 0; offset < bytes; offset += 2)
            qToUnaligned(quint16(32897), data.data() + offset);
        const auto rgb = writePage({Capture::byteOrder(16), {300.25, 599.75, {}},
                                   {{Layout::Rgb, 32, 16, 192, 24, true, bytes}}, bytes}, data, profile);
        QVERIFY(rgb);
        const auto gray = writePage({ByteOrder::Unspecified, {300.0, 600.0, {}},
                                    {{Layout::Gray, 32, 1, 4, 24, true, 96}}, 96}, QByteArray(96, char(0xff)));
        QVERIFY(gray);
        Options options;
        options.format = Format::Jpeg;
        QCOMPARE(options.jpegQuality, 95);
        QCOMPARE(ImageExport::plan(*rgb, options).outputDepth, 8);
        QCOMPARE(ImageExport::plan(*gray, options).outputDepth, 8);
        const auto high = directory.filePath(u"high.jpg"_s);
        const auto low = directory.filePath(u"low.jpg"_s);
        int highQuantizer = 0, lowQuantizer = 0;
        QCOMPARE(exportTo(rgb, options, {high, {}}), Error::None);
        readJpeg(high, profile, 3, highQuantizer, 128);
        options.jpegQuality = 25;
        QCOMPARE(exportTo(rgb, options, {low, {}}), Error::None);
        readJpeg(low, profile, 3, lowQuantizer, 128);
        QVERIFY(highQuantizer > 0 && lowQuantizer > highQuantizer);
        QCOMPARE(exportTo(gray, options, *ImageExport::inspectDestination(low)), Error::None);
        readJpeg(low, {}, 1, lowQuantizer, 0);
    }

    void destinationProtection()
    {
        const auto page = referencePage(8, Layout::Gray);
        QVERIFY(page);
        QTemporaryDir directory(m_cache.path() + u"/destination-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto output = directory.filePath(u"result.png"_s);
        const auto empty = ImageExport::inspectDestination(output);
        QVERIFY(empty && !empty->existingFile);
        QVERIFY(put(output, "previous contents"));
        QCOMPARE(exportTo(page, {}, *empty), Error::DestinationChanged);
        QCOMPARE(contents(output), "previous contents");
        const auto existing = ImageExport::inspectDestination(output);
        QVERIFY(existing && existing->existingFile);
        QVERIFY(put(output, "concurrently modified contents"));
        QCOMPARE(exportTo(page, {}, *existing), Error::DestinationChanged);
        QCOMPARE(contents(output), "concurrently modified contents");
        const auto link = directory.filePath(u"link.png"_s);
        QVERIFY(QFile::link(output, link));
        QVERIFY(!ImageExport::inspectDestination(link));
        QVERIFY(!ImageExport::inspectDestination(directory.path()));
        QCOMPARE(exportTo(page, {}, {directory.filePath(u"missing/result.png"_s), {}}), Error::Destination);
        QCOMPARE(exportTo(page, {}, *ImageExport::inspectDestination(output)), Error::None);
        QVERIFY(contents(output).startsWith("\x89PNG"));
        QVERIFY(QDir(directory.path()).entryList({u".nanoscan-*"_s}, QDir::Hidden | QDir::Files).isEmpty());
    }

    void sourceReadFailure()
    {
        const auto page = referencePage(8, Layout::Gray);
        QVERIFY(page);
        const auto source = m_cache.filePath(u"io.github.nanotank.NanoScanStudio-active-jobs-v1/instance-"_s
            + page->target().instance + u"/job-"_s + page->target().job + u"/source.raw"_s);
        // Introduce a short read in a validated, disposable fixture.
        QVERIFY(QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(put(source, "short source"));
        QVERIFY(QFile::setPermissions(source, QFileDevice::ReadOwner));

        QTemporaryDir directory(m_cache.path() + u"/read-failure-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto output = directory.filePath(u"result.png"_s);
        QCOMPARE(exportTo(page, {}, {output, {}}), Error::SourceRead);
        QVERIFY(!QFileInfo::exists(output));
        QVERIFY(put(output, "previous contents"));
        QCOMPARE(exportTo(page, {}, *ImageExport::inspectDestination(output)), Error::SourceRead);
        QCOMPARE(contents(output), "previous contents");
        QVERIFY(QDir(directory.path()).entryList({u".nanoscan-*"_s}, QDir::Hidden | QDir::Files).isEmpty());
    }

    void pdfLossless()
    {
        const auto command = QStandardPaths::findExecutable(u"qpdf"_s);
        if (command.isEmpty())
            QSKIP("Independent PDF stream checks require qpdf.");
        const auto profile = QColorSpace(QColorSpace::SRgb).iccProfile();
        const QList<PdfExport::Page> pages{{referencePage(16, Layout::Red, profile), 1},
                                          {referencePage(1, Layout::Gray), 0},
                                          {referencePage(8, Layout::Red), 2},
                                          {referencePage(1, Layout::Rgb), 3}};
        for (const auto &page : pages)
            QVERIFY(page.source);
        QTemporaryDir directory(m_cache.path() + u"/pdf-lossless-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(u"lossless.pdf"_s);
        QCOMPARE(PdfExport::start(pages, {}, {path, {}}).result.result(), Error::None);
        QVERIFY(qpdf(command, path, {u"--check"_s}));
        const auto json = qpdf(command, path, {u"--json"_s, u"--json-key=qpdf"_s, u"--json-key=pages"_s});
        QVERIFY(json);
        const auto root = QJsonDocument::fromJson(*json).object();
        const auto objects = root.value("qpdf"_L1).toArray().at(1).toObject();
        const auto entries = root.value("pages"_L1).toArray();
        QCOMPARE(entries.size(), pages.size());
        const double w = ReferenceWidth * 72.0 / 300.25;
        const double h = ReferenceHeight * 72.0 / 599.75;
        for (qsizetype i = 0; i < entries.size(); ++i) {
            const auto entry = entries.at(i).toObject();
            const auto pageObject = pdfObject(objects, entry.value("object"_L1)).value("value"_L1).toObject();
            const auto box = pageObject.value("/MediaBox"_L1).toArray();
            QCOMPARE(box.size(), 4);
            const int turns = pages.at(i).clockwiseTurns;
            QVERIFY(qAbs(box.at(2).toDouble() - (turns % 2 ? h : w)) < 1e-8);
            QVERIFY(qAbs(box.at(3).toDouble() - (turns % 2 ? w : h)) < 1e-8);
            const auto content = pdfStream(command, path, pageObject.value("/Contents"_L1));
            QVERIFY(content);
            const auto matrix = content->split('\n').value(1).split(' ');
            QCOMPARE(matrix.size(), 7);
            const std::array<std::array<double, 6>, 4> expected{{
                {w, 0, 0, h, 0, 0}, {0, -w, h, 0, 0, w}, {-w, 0, 0, -h, w, h}, {0, w, -h, 0, h, 0},
            }};
            for (int j = 0; j < 6; ++j)
                QVERIFY(qAbs(matrix.at(j).toDouble() - expected[turns][j]) < 1e-8);
            const auto imageRef = entry.value("images"_L1).toArray().first().toObject().value("object"_L1);
            const auto fields = pdfObject(objects, imageRef).value("stream"_L1).toObject().value("dict"_L1).toObject();
            const auto &frame = pages.at(i).source->image().frames.front();
            const int channels = frame.format == Layout::Gray ? 1 : 3;
            QCOMPARE(fields.value("/Filter"_L1).toString(), u"/FlateDecode"_s);
            QCOMPARE(fields.value("/BitsPerComponent"_L1).toInt(), frame.depth);
            QCOMPARE(fields.value("/Interpolate"_L1).toBool(true), false);
            QCOMPARE(fields.value("/Width"_L1).toInt(), ReferenceWidth);
            QCOMPARE(fields.value("/Height"_L1).toInt(), ReferenceHeight);
            if (i == 0) {
                const auto color = fields.value("/ColorSpace"_L1).toArray();
                QCOMPARE(color.at(0).toString(), u"/ICCBased"_s);
                const auto icc = pdfStream(command, path, color.at(1));
                QVERIFY(icc);
                QCOMPARE(*icc, profile);
            }
            const auto raw = pdfStream(command, path, imageRef);
            QVERIFY(raw);
            const int stride = (ReferenceWidth * channels * frame.depth + 7) / 8;
            QCOMPARE(raw->size(), stride * ReferenceHeight);
            for (int y = 0; y < ReferenceHeight; ++y)
                compareRow(QByteArrayView(*raw).sliced(y * stride, stride), y, channels, frame.depth, frame.depth, true);
        }
    }

    void pdfJpegAndMissingResolution()
    {
        const auto command = QStandardPaths::findExecutable(u"qpdf"_s);
        if (command.isEmpty())
            QSKIP("Independent PDF stream checks require qpdf.");
        constexpr int Width = 32;
        constexpr int Height = 24;
        constexpr int Stride = Width * 6;
        const Image image{Capture::byteOrder(16), {300.0, {}, {}},
            {{Layout::Rgb, Width, 16, Stride, Height, true, Stride * Height}}, Stride * Height,
            {}, Capture::Geometry{450.0, {}, {}}};
        const QList<PdfExport::Page> pages{{writePage(image, QByteArray(Stride * Height, char(180))), 0}};
        QVERIFY(pages.front().source);
        QTemporaryDir directory(m_cache.path() + u"/pdf-jpeg-XXXXXX"_s);
        QVERIFY(directory.isValid());
        auto output = directory.filePath(u"jpeg.pdf"_s);
        PdfExport::Options options{true, 20, true, {}};
        const auto plan = PdfExport::plan(pages, options);
        QCOMPARE(plan.missingDpiPages, 1);
        QCOMPARE(plan.reducedPages, 1);
        QCOMPARE(PdfExport::start(pages, options, {output, {}}).result.result(), Error::InvalidOptions);
        QVERIFY(!QFileInfo::exists(output));
        options.missingDpi = 225.0;
        QByteArray previous;
        for (const int quality : {20, 95}) {
            options.jpegQuality = quality;
            output = directory.filePath(QString::number(quality) + ".pdf"_L1);
            QCOMPARE(PdfExport::start(pages, options, {output, {}}).result.result(), Error::None);
            const auto json = qpdf(command, output, {u"--json"_s, u"--json-key=qpdf"_s, u"--json-key=pages"_s});
            QVERIFY(json);
            const auto root = QJsonDocument::fromJson(*json).object();
            const auto objects = root.value("qpdf"_L1).toArray().at(1).toObject();
            const auto entry = root.value("pages"_L1).toArray().first().toObject();
            const auto box = pdfObject(objects, entry.value("object"_L1)).value("value"_L1).toObject().value("/MediaBox"_L1).toArray();
            QVERIFY(qAbs(box.at(2).toDouble() - Width * 72.0 / 450.0) < 1e-8);
            QVERIFY(qAbs(box.at(3).toDouble() - Height * 72.0 / 225.0) < 1e-8);
            const auto imageRef = entry.value("images"_L1).toArray().first().toObject().value("object"_L1);
            const auto fields = pdfObject(objects, imageRef).value("stream"_L1).toObject().value("dict"_L1).toObject();
            QCOMPARE(fields.value("/Filter"_L1).toString(), u"/DCTDecode"_s);
            QCOMPARE(fields.value("/BitsPerComponent"_L1).toInt(), 8);
            const auto encoded = pdfStream(command, output, imageRef, true);
            QVERIFY(encoded);
            const auto jpeg = QImage::fromData(*encoded, "JPEG");
            QCOMPARE(jpeg.size(), QSize(Width, Height));
            QVERIFY(qAbs(jpeg.pixelColor(0, 0).red() - 180) <= 3);
            QVERIFY(*encoded != previous);
            previous = *encoded;
        }
    }

    void pdfLargeAndInterrupted()
    {
        constexpr int Width = 5000;
        constexpr int Height = 3500;
        constexpr qint64 Bytes = qint64(Width) * Height * 6;
        QByteArray block(Capture::BlockBytes, Qt::Uninitialized);
        QRandomGenerator generator(501);
        for (qsizetype offset = 0; offset < block.size(); offset += 4)
            qToUnaligned(generator.generate(), block.data() + offset);
        const auto layout = Image{Capture::byteOrder(16), {600.0, 600.0, {}},
                                  {{Layout::Rgb, Width, 16, Width * 6, Height, true, Bytes}}, Bytes};
        const auto first = writePage(layout, block);
        block[0] = char(15);
        const auto second = writePage(layout, block);
        QVERIFY(first && second);
        const QList<PdfExport::Page> pages{{first, 0}, {second, 1}};
        QTemporaryDir directory(m_cache.path() + u"/pdf-large-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto output = directory.filePath(u"large.pdf"_s);
        QVERIFY(put(output, "previous contents"));
        QCOMPARE(PdfExport::start(pages, {}, {output, {}}).result.result(), Error::DestinationChanged);
        const auto cancelled = PdfExport::start(pages, {}, *ImageExport::inspectDestination(output));
        QTRY_VERIFY_WITH_TIMEOUT(cancelled.status->progress.load() > 0, 5000);
        cancelled.status->cancelled.store(true);
        QCOMPARE(cancelled.result.result(), Error::Cancelled);
        QCOMPARE(contents(output), "previous contents");
        QVERIFY(QDir(directory.path()).entryList({u".nanoscan-*"_s}, QDir::Hidden | QDir::Files).isEmpty());

        const auto baseline = residentAnonymous();
        QVERIFY(baseline > 0);
        auto peak = baseline;
        QElapsedTimer elapsed;
        elapsed.start();
        qint64 last = 0, gap = 0;
        QTimer timer;
        timer.setTimerType(Qt::PreciseTimer);
        timer.setInterval(5);
        connect(&timer, &QTimer::timeout, &timer, [&] {
            const auto now = elapsed.elapsed();
            gap = qMax(gap, now - last);
            last = now;
            peak = qMax(peak, residentAnonymous());
        });
        timer.start();
        const auto task = PdfExport::start(pages, {}, *ImageExport::inspectDestination(output));
        QTRY_VERIFY_WITH_TIMEOUT(task.result.isFinished(), 30000);
        timer.stop();
        QCOMPARE(task.result.result(), Error::None);
        QCOMPARE(task.status->progress.load(), 1000);
        QVERIFY(gap > 0 && gap < 250);
        QVERIFY(peak - baseline < 32 * 1024 * 1024);
        qInfo() << "PDF profile" << 2 * Bytes << "source bytes," << QFileInfo(output).size() << "output bytes,"
                << elapsed.elapsed() << "ms," << (peak - baseline) << "extra anonymous RSS bytes,"
                << gap << "ms longest interval on the 5 ms event timer";
        const auto command = QStandardPaths::findExecutable(u"qpdf"_s);
        if (!command.isEmpty()) {
            const auto count = qpdf(command, output, {u"--show-npages"_s});
            QVERIFY(count);
            QCOMPARE(count->trimmed(), "2");
        }
        // A later page stops being readable after validation. The first page may
        // already be staged, but publication must leave the prior PDF intact.
        const auto source = m_cache.filePath(u"io.github.nanotank.NanoScanStudio-active-jobs-v1/instance-"_s
            + second->target().instance + u"/job-"_s + second->target().job + u"/source.raw"_s);
        QVERIFY(QFile::setPermissions(source, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(put(source, "short source"));
        QVERIFY(QFile::setPermissions(source, QFileDevice::ReadOwner));
        const auto previousSize = QFileInfo(output).size();
        const QList<PdfExport::Page> broken{{referencePage(8, Layout::Gray), 0}, pages.at(1)};
        QVERIFY(broken.front().source);
        QCOMPARE(PdfExport::start(broken, {}, *ImageExport::inspectDestination(output)).result.result(), Error::SourceRead);
        QCOMPARE(QFileInfo(output).size(), previousSize);
        QVERIFY(QDir(directory.path()).entryList({u".nanoscan-*"_s}, QDir::Hidden | QDir::Files).isEmpty());
    }

    void largeResponsiveAndCancelled()
    {
        constexpr int Width = 8192;
        constexpr int Height = 4096;
        constexpr qint64 Bytes = qint64(Width) * Height * 6;
        QByteArray block(Capture::BlockBytes, Qt::Uninitialized);
        QRandomGenerator generator(4101);
        for (qsizetype offset = 0; offset < block.size(); offset += 4)
            qToUnaligned(generator.generate(), block.data() + offset);
        const auto page = writePage({Capture::byteOrder(16), {},
                                    {{Layout::Rgb, Width, 16, Width * 6, Height, true, Bytes}}, Bytes}, block);
        QVERIFY(page);
        QTemporaryDir directory(m_cache.path() + u"/large-XXXXXX"_s);
        QVERIFY(directory.isValid());
        const auto output = directory.filePath(u"result.png"_s);
        const auto baseline = residentAnonymous();
        QVERIFY(baseline > 0);
        auto peak = baseline;
        qint64 last = 0, gap = 0;
        int ticks = 0;
        QElapsedTimer elapsed;
        QTimer timer;
        timer.setTimerType(Qt::PreciseTimer);
        timer.setInterval(5);
        connect(&timer, &QTimer::timeout, &timer, [&] {
            const auto now = elapsed.elapsed();
            gap = qMax(gap, now - last);
            last = now;
            ++ticks;
            peak = qMax(peak, residentAnonymous());
        });
        timer.start();
        elapsed.start();
        Options fast;
        fast.pngCompression = 1;
        const auto task = ImageExport::start(page, fast, {output, {}});
        QTRY_VERIFY_WITH_TIMEOUT(task.result.isFinished(), 30000);
        const auto duration = elapsed.elapsed();
        timer.stop();
        QCOMPARE(task.result.result(), Error::None);
        QCOMPARE(task.status->progress.load(), 1000);
        QVERIFY(ticks > 5);
        QVERIFY(gap < 250);
        QVERIFY(peak - baseline < 32 * 1024 * 1024);
        qInfo() << "Export profile" << Bytes << "source bytes," << QFileInfo(output).size() << "output bytes,"
                << duration << "ms," << (peak - baseline) << "extra anonymous RSS bytes,"
                << gap << "ms longest interval on the 5 ms event timer";
        QVERIFY(QFile::remove(output));

        // Stop once actual rows have been written and verify the approved file survives.
        QVERIFY(put(output, "previous contents"));
        const auto cancelled = ImageExport::start(page, {}, *ImageExport::inspectDestination(output));
        QTRY_VERIFY_WITH_TIMEOUT(cancelled.status->progress.load() > 0, 5000);
        QVERIFY(!cancelled.result.isFinished());
        cancelled.status->cancelled.store(true);
        QCOMPARE(cancelled.result.result(), Error::Cancelled);
        QCOMPARE(contents(output), "previous contents");
        QVERIFY(QDir(directory.path()).entryList({u".nanoscan-*"_s}, QDir::Hidden | QDir::Files).isEmpty());

        // A new name claimed during encoding must survive the final publish step.
        const auto claimed = directory.filePath(u"claimed.png"_s);
        const auto racing = ImageExport::start(page, fast, {claimed, {}});
        QTRY_VERIFY_WITH_TIMEOUT(racing.status->progress.load() > 0, 5000);
        QVERIFY(!racing.result.isFinished());
        QVERIFY(put(claimed, "another writer"));
        QCOMPARE(racing.result.result(), Error::DestinationChanged);
        QCOMPARE(contents(claimed), "another writer");
        QVERIFY(QDir(directory.path()).entryList({u".nanoscan-*"_s}, QDir::Hidden | QDir::Files).isEmpty());
    }

    void cleanupTestCase()
    {
        QThreadPool::globalInstance()->waitForDone();
    }

private:
    QTemporaryDir m_cache{QDir::currentPath() + u"/test-image-export-XXXXXX"_s};
};

QTEST_MAIN(TestImageExport)
#include "test-image-export.moc"
