// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagecanvas.h"
#include "imagehistogram.h"
#include "pagesamples.h"
#include "imagetile.h"
#include "scanview.h"
#include "scangeometry.h"

#include <QAction>
#include <QComboBox>
#include <QDirIterator>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QIcon>
#include <QJsonArray>
#include <QLabel>
#include <QSettings>
#include <QScopeGuard>
#include <QScrollBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QToolBar>
#include <QToolButton>
#include <QWheelEvent>
#include <QtEndian>
#include <QtTest>

#include <algorithm>
#include <cmath>

using namespace NanoScanStudio;
using namespace Qt::StringLiterals;

namespace {

using Capture::ByteOrder;
using Capture::Format;
using ImageDisplay::TilePixels;

Capture::PageRef writePage(const Capture::Image &layout, QByteArrayView data)
{
    Capture::Problem problem;
    const auto store = Capture::JobStore::create(problem);
    const auto job = store ? store->createJob(problem) : nullptr;
    auto writer = job ? Capture::Writer::open(job->target(), problem) : nullptr;
    if (!writer)
        return {};
    if (data.isEmpty())
        return {};
    for (qint64 offset = 0; offset < layout.bytes;) {
        const auto start = offset % data.size();
        const auto count = std::min({layout.bytes - offset, qint64(data.size()) - start, qint64(Capture::BlockBytes)});
        if (writer->append(data.sliced(start, count)).error != Capture::Error::None)
            return {};
        offset += count;
    }
    if (writer->finish(layout.bytes).error != Capture::Error::None)
        return {};
    writer.reset();
    return job->validate(Capture::encodeImage(layout)).page;
}

Capture::PageRef grayPage(int width, int height, uchar shade, Capture::Geometry geometry = {})
{
    const int stride = width + 3;
    const qint64 bytes = qint64(stride) * height;
    return writePage({ByteOrder::Unspecified, geometry, {{Format::Gray, width, 8, stride, height, true, bytes}}, bytes},
                     QByteArray(int(qMin(qint64(Capture::BlockBytes), bytes)), char(shade)));
}

Capture::PageRef rgb16Page(int width, int height, std::span<const quint16> samples)
{
    const int stride = width * 6;
    const qint64 bytes = qint64(stride) * height;
    const QByteArrayView data(reinterpret_cast<const char *>(samples.data()), qsizetype(samples.size_bytes()));
    const Capture::Image image{Capture::byteOrder(16), {300.0, 600.0, {}},
                               {{Format::Rgb, width, 16, stride, height, true, bytes}}, bytes};
    if (bytes > data.size() && data.size() < Capture::BlockBytes)
        return writePage(image, data.toByteArray().repeated(Capture::BlockBytes / data.size()));
    return writePage(image, data);
}

int sampleValue(int depth, int x, int y, int c)
{
    if (depth == 1)
        return ((x >> c) + y + c) % 2;
    if (depth == 8)
        return (3 * x + 17 * y + 71 * c) % 256;
    // Values on opposite sides of an 8-bit rounding boundary share a high byte.
    const int base = (x + 29 * y + 59 * c) % 200;
    return 257 * base + 128 + (x % 2);
}

QColor viewportPixel(const ImageCanvas &canvas, QPointF pos)
{
    const auto display = canvas.viewport()->grab().toImage();
    const auto physical = (pos * display.devicePixelRatio()).toPoint();
    return display.pixelColor(physical);
}

void wheel(ImageCanvas &canvas, QPointF point, QPoint delta)
{
    auto *viewport = canvas.viewport();
    QWheelEvent event(point, viewport->mapToGlobal(point.toPoint()), {}, delta, Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(viewport, &event);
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

class TestImageView : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(m_cache.isValid());
        qputenv("XDG_CACHE_HOME", QFile::encodeName(m_cache.path()));
        QLocale::setDefault(QLocale::c());
        qApp->setOrganizationName(u"NanoTank"_s);
        qApp->setApplicationName(u"NanoScanStudioImageTest"_s);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_cache.path());
    }

    void init()
    {
        QSettings().clear();
    }

    void cleanupTestCase()
    {
        QThreadPool::globalInstance()->waitForDone();
    }

    void rotatedTiles()
    {
        std::array<quint16, 18> source;
        for (size_t i = 0; i < source.size(); ++i)
            source[i] = quint16(257 * (i * 13 + 1));
        const auto page = rgb16Page(3, 2, source);
        QVERIFY(page);
        const std::atomic_bool cancelled{false};
        const auto original = ImageDisplay::renderTile(*page, {0, 0, 1, 1}, cancelled);
        QCOMPARE(original.size(), QSize(3, 2));
        const auto right = ImageDisplay::renderTile(*page, {0, 0, 1, 1}, cancelled, 1);
        const auto upsideDown = ImageDisplay::renderTile(*page, {0, 0, 1, 1}, cancelled, 2);
        const auto left = ImageDisplay::renderTile(*page, {0, 0, 1, 1}, cancelled, 3);
        QCOMPARE(right.size(), QSize(2, 3));
        QCOMPARE(upsideDown.size(), QSize(3, 2));
        QCOMPARE(left.size(), QSize(2, 3));
        for (int y = 0; y < 2; ++y) {
            for (int x = 0; x < 3; ++x) {
                QCOMPARE(right.pixel(1 - y, x), original.pixel(x, y));
                QCOMPARE(upsideDown.pixel(2 - x, 1 - y), original.pixel(x, y));
                QCOMPARE(left.pixel(y, 2 - x), original.pixel(x, y));
            }
        }
    }

    void sourceLayouts_data()
    {
        QTest::addColumn<int>("depth");
        QTest::addColumn<QString>("layout");
        QTest::addColumn<int>("width");
        for (const int depth : {1, 8, 16}) {
            for (const auto layout : {u"gray"_s, u"packed"_s, u"planar"_s}) {
                const auto name = QString::number(depth) + u'-' + layout;
                QTest::newRow(qPrintable(name)) << depth << layout << TilePixels + 3;
            }
        }
        QTest::newRow("16-planar-wide") << 16 << u"planar"_s << 4099;
    }

    void sourceLayouts()
    {
        QFETCH(int, depth);
        QFETCH(QString, layout);
        QFETCH(int, width);
        constexpr int height = 3;
        const bool gray = layout == "gray"_L1;
        const bool packed = layout == "packed"_L1;
        const QList<Format> formats = gray ? QList{Format::Gray} : packed ? QList{Format::Rgb}
                                                   : QList{Format::Blue, Format::Red, Format::Green};
        Capture::Image image{Capture::byteOrder(depth), {}, {}};
        QByteArray raw;
        for (int i = 0; i < formats.size(); ++i) {
            const auto format = formats[i];
            const int count = packed ? 3 : 1;
            const int rowSamples = count * (depth == 1 ? (width + 7) / 8 : width * depth / 8);
            const int stride = rowSamples + 3 + i;
            image.frames.push_back({format, width, depth, stride, -1, i == formats.size() - 1, stride * height});
            for (int y = 0; y < height; ++y) {
                QByteArray row(stride, char(0xde));
                std::fill_n(row.data(), rowSamples, char(0));
                for (int x = 0; x < width; ++x) {
                    for (int c = 0; c < count; ++c) {
                        const int plane = (gray || packed) ? c : int(format) - int(Format::Red);
                        const int sample = sampleValue(depth, x, y, plane);
                        if (depth == 1)
                            row[(x / 8) * count + c] |= char(sample << (7 - x % 8));
                        else if (depth == 8)
                            row[x * count + c] = char(sample);
                        else
                            qToUnaligned(quint16(sample), row.data() + 2 * (x * count + c));
                    }
                }
                raw += row;
            }
        }
        image.bytes = raw.size();
        const auto page = writePage(image, raw);
        QVERIFY(page);

        std::atomic_bool cancelled{false};
        for (int column : {0, width / TilePixels}) {
            const auto tile = ImageDisplay::renderTile(*page, {column, 0, 1, 1}, cancelled);
            QCOMPARE(tile.size(), QSize(column == 0 ? TilePixels : 3, height));
            for (int y = 0; y < height; ++y) {
                for (int localX = 0; localX < tile.width(); ++localX) {
                    const int x = column * TilePixels + localX;
                    const auto channel = [&](int c) {
                        const int sample = sampleValue(depth, x, y, gray ? 0 : c);
                        return depth == 1 ? (gray ? 1 - sample : sample) * 255
                                          : depth == 16 ? qRound(255.0 * sample / 65535) : sample;
                    };
                    QCOMPARE(tile.pixel(localX, y), qRgb(channel(0), channel(1), channel(2)));
                }
            }
        }
        const auto coarse = ImageDisplay::renderTile(*page, {0, 0, 2, 2}, cancelled);
        QCOMPARE(coarse.size(), QSize(qMin(TilePixels, (width + 1) / 2), (height + 1) / 2));
        if (gray && depth == 1)
            QCOMPARE(coarse.pixelColor(0, 0), QColor(128, 128, 128));
        using namespace ImageHistogram;
        const auto histogram = calculate(*page, cancelled);
        QVERIFY(histogram);
        QCOMPARE(histogram->pixels, quint64(width * height));
        QCOMPARE(histogram->depth, depth);
        QCOMPARE(histogram->isColor(), !gray);
        const size_t levels = 1u << depth;
        Bins expectedR(levels), expectedG(levels), expectedB(levels);
        Bins expectedBrightness(depth == 1 ? 256 : levels);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const int r = sampleValue(depth, x, y, 0);
                if (gray) {
                    ++expectedR[depth == 1 ? 1 - r : r];
                    continue;
                }
                const int g = sampleValue(depth, x, y, 1);
                const int b = sampleValue(depth, x, y, 2);
                ++expectedR[r];
                ++expectedG[g];
                ++expectedB[b];
                const int code = qRound((0.2126 * r + 0.7152 * g + 0.0722 * b) * (depth == 1 ? 255 : 1));
                ++expectedBrightness[code];
            }
        }
        QVERIFY(histogram->bins(gray ? Channel::Gray : Channel::Red) == expectedR);
        if (!gray) {
            QVERIFY(histogram->bins(Channel::Green) == expectedG);
            QVERIFY(histogram->bins(Channel::Blue) == expectedB);
            QVERIFY(histogram->bins(Channel::Brightness) == expectedBrightness);
        }

        QByteArray after(raw.size(), Qt::Uninitialized);
        QCOMPARE(page->read(0, std::span(after.data(), size_t(after.size()))), after.size());
        QCOMPARE(after, raw);
        cancelled.store(true);
        QVERIFY(ImageDisplay::renderTile(*page, {0, 0, 1, 1}, cancelled).isNull());
        QVERIFY(!ImageHistogram::calculate(*page, cancelled));
    }

    void nativeHistogramEndpoints()
    {
        using namespace ImageHistogram;
        const Capture::Frame layout{Format::Rgb, 1, 16, 6, 1, true, 6};
        const uchar big[]{0x12, 0x34, 0x12, 0x35, 0xff, 0xff};
        const uchar little[]{0x34, 0x12, 0x35, 0x12, 0xff, 0xff};
        QCOMPARE(PageSamples::nativeSample(big, layout, ByteOrder::BigEndian, 0, 0), 0x1234);
        QCOMPARE(PageSamples::nativeSample(little, layout, ByteOrder::LittleEndian, 0, 1), 0x1235);
        QCOMPARE(PageSamples::nativeSample(big, layout, ByteOrder::BigEndian, 0, 2), 65535);

        const std::array<quint16, 12> source{0, 65535, 0, 1, 0, 0, 2, 65535, 65534, 65535, 65534, 65534};
        const auto page = rgb16Page(4, 1, source);
        QVERIFY(page);
        std::atomic_bool cancelled{false};
        const auto histogram = calculate(*page, cancelled);
        QVERIFY(histogram);
        const auto &red = histogram->bins(Channel::Red);
        QCOMPARE(red.size(), 65536);
        QCOMPARE(red[0], 1u);
        QCOMPARE(red[1], 1u);
        QCOMPARE(red[2], 1u);
        QCOMPARE(red[65535], 1u);
        QCOMPARE(histogram->bins(Channel::Green).back(), 2u);
        QCOMPARE(histogram->bins(Channel::Blue).front(), 2u);
        QCOMPARE(histogram->bins(Channel::Blue).back(), 0u);
        QCOMPARE(histogram->bins(Channel::Brightness)[0], 1u);
    }

    void diagnosticsPanel_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }

    void diagnosticsPanel()
    {
        QFETCH(bool, dark);
        QTemporaryDir emptyTheme(m_cache.path() + u"/empty-theme-XXXXXX"_s);
        QVERIFY(emptyTheme.isValid());
        const auto theme = QIcon::themeName();
        const auto fallbackTheme = QIcon::fallbackThemeName();
        const auto paths = QIcon::themeSearchPaths();
        const auto fallbackPaths = QIcon::fallbackSearchPaths();
        const auto restoreTheme = qScopeGuard([&] {
            QIcon::setThemeSearchPaths(paths);
            QIcon::setFallbackSearchPaths(fallbackPaths);
            QIcon::setThemeName(theme);
            QIcon::setFallbackThemeName(fallbackTheme);
        });
        QIcon::setThemeSearchPaths({emptyTheme.path()});
        QIcon::setFallbackSearchPaths({emptyTheme.path()});
        QIcon::setThemeName(u"missing-histogram-test-theme"_s);
        QIcon::setFallbackThemeName(u"missing-histogram-test-theme"_s);
        QVERIFY(QIcon::fromTheme(u"office-chart-bar"_s).isNull());

        ScanView view(ScanView::Kind::Result);
        view.resize(740, 520);
        QPalette colors = view.palette();
        colors.setColor(QPalette::Base, dark ? QColor(20, 23, 28) : QColor(250, 249, 246));
        colors.setColor(QPalette::Text, dark ? Qt::white : Qt::black);
        colors.setColor(QPalette::Window, colors.color(QPalette::Base));
        colors.setColor(QPalette::Button, colors.color(QPalette::Base));
        colors.setColor(QPalette::ButtonText, colors.color(QPalette::Text));
        view.setPalette(colors);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        auto *action = view.findChild<QAction *>(u"toggleDiagnostics"_s);
        auto *panel = view.findChild<QWidget *>(u"imageDiagnostics"_s);
        auto *plot = view.findChild<QWidget *>(u"histogramPlot"_s);
        auto *channels = view.findChild<QComboBox *>(u"histogramChannel"_s);
        auto *black = view.findChild<QLabel *>(u"blackClipping0"_s);
        auto *white = view.findChild<QLabel *>(u"whiteClipping1"_s);
        QVERIFY(action && panel && plot && channels && black && white);
        auto *tools = view.findChild<QToolBar *>();
        QVERIFY(tools);
        auto *toggle = qobject_cast<QToolButton *>(tools->widgetForAction(action));
        QVERIFY(toggle && toggle->isVisible());
        QCOMPARE(toggle->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
        QCOMPARE(toggle->text(), u"Histogram"_s);
        QCOMPARE(toggle->toolTip(), u"Show or hide the histogram and clipping percentages."_s);
        QVERIFY(!action->isEnabled() && !panel->isVisible());

        const std::array<quint16, 12> samples{0, 65535, 0, 1, 0, 0, 2, 65535, 65534, 65535, 65534, 65534};
        const auto page = rgb16Page(4, 1, samples);
        QVERIFY(page);
        view.setPage(page);
        auto *canvas = view.findChild<ImageCanvas *>();
        const int before = canvas->height();
        QVERIFY(action->isEnabled() && !panel->isVisible());
        const auto iconInk = [toggle] {
            const auto icon = toggle->icon().pixmap(QSize(16, 16)).toImage();
            return icon.isNull() ? QColor{} : icon.pixelColor(icon.width() * 13 / 24, icon.height() / 2);
        };
        QCOMPARE(iconInk(), QColor(dark ? u"#55c69d"_s : u"#087f58"_s));
        QTest::mouseClick(toggle, Qt::LeftButton);
        QTRY_COMPARE(black->text(), u"25.00"_s);
        QCOMPARE(white->text(), u"50.00"_s);
        QVERIFY(white->toolTip().contains(u"2 of 4"_s));
        QCOMPARE(channels->count(), 5);
        const auto *meta = view.findChild<QLabel *>(u"scanMetadata"_s);
        QVERIFY(meta->text().contains(u"4 × 1 px"_s));
        QVERIFY(meta->text().contains(u"300 × 600 dpi"_s));
        QVERIFY(meta->text().contains(u"16 bit"_s));
        QVERIFY(canvas->height() < before);
        const auto rgb = plot->grab().toImage();
        QCOMPARE(rgb.pixelColor(4, 4), colors.color(QPalette::Base));
        channels->setCurrentIndex(4);
        QVERIFY(plot->grab().toImage() != rgb);

        ScanView restored(ScanView::Kind::Result);
        QVERIFY(restored.findChild<QAction *>(u"toggleDiagnostics"_s)->isChecked());
        QTest::mouseClick(toggle, Qt::LeftButton);
        QTRY_COMPARE(canvas->height(), before);
        QVERIFY(!QSettings().value(u"ImageView/diagnosticsVisible"_s).toBool());
        QTest::mouseClick(toggle, Qt::LeftButton);
        QCOMPARE(black->text(), u"25.00"_s);

        // Seven white pixels and one black pixel, with ignored padding and tail bits.
        const QByteArray packed = QByteArray::fromHex("80ff");
        const auto binary = writePage({ByteOrder::Unspecified, {}, {{Format::Gray, 8, 1, 2, 1, true, 2}}, 2}, packed);
        QVERIFY(binary);
        view.setPage(binary);
        QVERIFY(black->text().isEmpty());
        QTRY_COMPARE(black->text(), u"12.50"_s);
        QCOMPARE(view.findChild<QLabel *>(u"whiteClipping0"_s)->text(), u"87.50"_s);
        QCOMPARE(channels->count(), 1);
        colors.setColor(QPalette::Window, dark ? Qt::white : Qt::black);
        view.setPalette(colors);
        QCOMPARE(iconInk(), QColor(dark ? u"#087f58"_s : u"#55c69d"_s));
        view.setPage({});
        QVERIFY(!panel->isVisible() && !action->isEnabled());
        QVERIFY(black->text().isEmpty());
    }

    void largeHistogramAndPageChanges()
    {
        const std::array<quint16, 3> color{0, 65535, 65534};
        auto large = rgb16Page(8192, 4096, color);
        QVERIFY(large);
        const auto small = grayPage(64, 32, 255);
        QVERIFY(small);
        ScanView view(ScanView::Kind::Result);
        view.resize(800, 580);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *canvas = view.findChild<ImageCanvas *>();
        auto *action = view.findChild<QAction *>(u"toggleDiagnostics"_s);
        auto *black = view.findChild<QLabel *>(u"blackClipping0"_s);
        auto *white = view.findChild<QLabel *>(u"whiteClipping0"_s);
        auto *status = view.findChild<QLabel *>(u"histogramStatus"_s);
        view.setPage(large);
        const auto initialRss = residentAnonymous();
        QVERIFY(initialRss > 0);
        qint64 peak = initialRss;
        QTimer timer;
        QElapsedTimer elapsed;
        int ticks = 0;
        qint64 previous = 0;
        qint64 longest = 0;
        connect(&timer, &QTimer::timeout, &view, [&] {
            ++ticks;
            peak = qMax(peak, residentAnonymous());
            longest = qMax(longest, elapsed.elapsed() - previous);
            previous = elapsed.elapsed();
        });
        elapsed.start();
        timer.start(5);
        action->trigger();
        QVERIFY(status->isVisible());
        canvas->setZoomPercent(150);
        wheel(*canvas, canvas->viewport()->rect().center(), {0, 120});
        QTRY_COMPARE_WITH_TIMEOUT(black->text(), u"100.00"_s, 8000);
        const auto duration = elapsed.elapsed();
        timer.stop();
        QVERIFY(ticks > 0 && longest < 500);
        QVERIFY(peak - initialRss < 32 * 1024 * 1024);
        qInfo() << "Histogram profile" << large->image().bytes << "source bytes," << duration << "ms,"
                << peak - initialRss << "additional anonymous resident bytes," << longest << "ms longest timer gap";

        canvas->horizontalScrollBar()->setValue(canvas->horizontalScrollBar()->maximum() / 2);
        canvas->fitToView();
        QCOMPARE(black->text(), u"100.00"_s);
        QVERIFY(!status->isVisible());

        view.setPage(small);
        QTRY_COMPARE(white->text(), u"100.00"_s);
        const QString job = large->target().job;
        std::weak_ptr<const Capture::Page> obsolete = large;
        view.setPage(std::move(large));
        QVERIFY(black->text().isEmpty() && status->isVisible());
        QTest::qWait(10);
        view.setPage(small);
        QTRY_COMPARE(white->text(), u"100.00"_s);
        QTRY_VERIFY(obsolete.expired());
        QTRY_VERIFY(!containsJob(job));
        QCOMPARE(black->text(), u"0.00"_s);
        QVERIFY(!status->isVisible());
        view.setPage({});
    }

    void boxReduction()
    {
        const QByteArray stripe = QByteArray::fromHex("00ff00ff00ff00ff0080");
        const auto page = writePage({ByteOrder::Unspecified, {}, {{Format::Gray, 10, 8, 10, 4, true, 40}}, 40}, stripe);
        QVERIFY(page);
        std::atomic_bool cancelled{false};
        const auto tile = ImageDisplay::renderTile(*page, {0, 0, 4, 4}, cancelled);
        QCOMPARE(tile.size(), QSize(3, 1));
        QCOMPARE(tile.pixelColor(0, 0), QColor(128, 128, 128));
        QCOMPARE(tile.pixelColor(1, 0), QColor(128, 128, 128));
        QCOMPARE(tile.pixelColor(2, 0), QColor(64, 64, 64));
    }

    void geometryConstraints()
    {
        using namespace ScanGeometry;
        const QJsonObject range{{"kind"_L1, "range"_L1}, {"min"_L1, 5}, {"max"_L1, 154}, {"quant"_L1, 10}};
        const QJsonObject words{{"kind"_L1, "words"_L1}, {"values"_L1, QJsonArray{85, 25, 45, 145}}};
        const auto option = [](const char *name, const char *unit, qint64 value, QJsonObject domain) {
            return QJsonObject{{"name"_L1, QLatin1StringView(name)}, {"unit"_L1, QLatin1StringView(unit)},
                               {"type"_L1, "int"_L1}, {"size"_L1, 4}, {"active"_L1, true},
                               {"writable"_L1, true}, {"value"_L1, value}, {"constraint"_L1, domain}};
        };
        QJsonArray options{option("x-resolution", "dpi", 254, range), option("y-resolution", "dpi", 127, range),
                           option("tl-x", "pixel", 35, range), option("tl-y", "pixel", 45, words),
                           option("br-x", "pixel", 75, range), option("br-y", "pixel", 85, words)};
        const auto read = [&] { return QJsonObject{{"options"_L1, options}}; };
        const QRectF desired(0.65, 5.2, 10.37, 16.03);
        const auto planned = expanded(desired, 1);
        const auto maximum = bounds(read());
        QVERIFY(std::abs(maximum.left() - 0.5) < Epsilon);
        QVERIFY(std::abs(maximum.right() - 14.5) < Epsilon);
        QVERIFY(std::abs(maximum.top() - 5) < Epsilon);
        QVERIFY(covers(maximum, desired));
        QVERIFY(!covers(maximum, planned));
        QCOMPARE(resolutionControls(read()).size(), 2);

        QList<qint64> targets;
        while (const auto change = nextEdge(read(), planned)) {
            QVERIFY(targets.size() < 4);
            targets.append(change->target);
            for (qsizetype i = 0; i < options.size(); ++i) {
                auto entry = options.at(i).toObject();
                if (entry.value("name"_L1) == change->option.descriptor.value("name"_L1)) {
                    entry.insert("value"_L1, change->target);
                    options.replace(i, entry);
                }
            }
        }
        QCOMPARE(targets, (QList<qint64>{5, 25, 125, 145}));
        QVERIFY(covers(millimeters(reported(read())), desired));
        QVERIFY(!covers(millimeters(reported(read())), planned));
        options.removeLast();
        QVERIFY(!bounds(read()).isValid());
    }

    void nativeRasterShortfalls()
    {
        using namespace ScanGeometry;
        using Capture::Coordinate;
        using Capture::Unit;
        Capture::Geometry geometry{100.0, 100.0, {Coordinate{Unit::Millimeters, 0}, Coordinate{Unit::Millimeters, 0},
                                                  Coordinate{Unit::Millimeters, 211.8806}, Coordinate{Unit::Millimeters, 355.5674}}};
        Capture::Image image{ByteOrder::Unspecified, geometry,
            {{Format::Rgb, 816, 8, 2448, 1145, true, 2802960}}, 2802960,
            Capture::RasterEstimate{825, 1391}, geometry};
        const auto map = mapRaster(image);
        QVERIFY(map.approximate);
        QCOMPARE(map.area.topLeft(), QPointF(0, 0));
        QVERIFY(std::abs(map.area.width() - 207.264) < Epsilon);
        QVERIFY(std::abs(map.area.height() - 290.83) < Epsilon);
        QVERIFY(!covers(map.area, QRectF(6, 285, 10, 15)));
        QVERIFY(covers(map.area, QRectF(12, 19, 27, 25)));

        image.startedGeometry->edges[0] = Coordinate{Unit::Millimeters, 2};
        QVERIFY(geometryChangedDuringCapture(image));
        QVERIFY(!mapRaster(image).area.isValid());
        image.startedGeometry.reset();
        QVERIFY(!mapRaster(image).area.isValid());
        image.startedGeometry = geometry;
        image.estimate->height = -1;
        QVERIFY(!mapRaster(image).area.isValid());

        geometry = {1200.0, 1200.0, {Coordinate{Unit::Millimeters, 64.49409}, Coordinate{Unit::Millimeters, 73.19330},
                                      Coordinate{Unit::Millimeters, 91.59161}, Coordinate{Unit::Millimeters, 98.79095}}};
        image = {ByteOrder::Unspecified, geometry, {{Format::Rgb, 1280, 8, 3840, 1209, true, 4642560}},
                 4642560, Capture::RasterEstimate{1280, 1209}, geometry};
        const auto planned = expanded(QRectF(65.6, 74.4, 24.9, 23.2), 1);
        QVERIFY(covers(mapRaster(image).area, planned));
        QVERIFY(!mapRaster(image).approximate);
        image.startedGeometry->xDpi = 300;
        QVERIFY(!mapRaster(image).area.isValid());
    }

    void widerAlignedRaster()
    {
        using namespace ScanGeometry;
        using Capture::Coordinate;
        using Capture::Unit;
        const Capture::Geometry geometry{1200.0, 1200.0, {
            Coordinate{Unit::Millimeters, 10.999}, Coordinate{Unit::Millimeters, 17.7984},
            Coordinate{Unit::Millimeters, 40.1963}, Coordinate{Unit::Millimeters, 45.4959}}};
        Capture::Image image{ByteOrder::Unspecified, geometry,
            {{Format::Rgb, 1392, 8, 4176, 1309, true, 5466384}}, 5466384,
            Capture::RasterEstimate{1380, 1309}, geometry};
        const auto mapping = mapRaster(image);
        QVERIFY(mapping.approximate);
        const auto accepted = millimeters(geometry);
        const auto covered = accepted.intersected(mapping.area);
        QVERIFY(covers(covered, QRectF(11.0744, 17.8501, 29.1, 27.6)));
        QVERIFY(covers(mapping.area, QRectF(40.2, 20, 0.1, 1)));
        QVERIFY(!covers(covered, QRectF(40.2, 20, 0.1, 1)));

        image.frames.front().width = 1391;
        QVERIFY(!mapRaster(image).area.isValid());
        image.frames.front().width = 1536;
        QVERIFY(!mapRaster(image).area.isValid());
    }

    void equivalentQuantizedOptions()
    {
        using namespace ScanGeometry;
        const QJsonObject range{{"kind"_L1, "range"_L1}, {"min"_L1, 0}, {"max"_L1, 23304601}, {"quant"_L1, 6553}};
        const QJsonObject before{{"name"_L1, "br-y"_L1}, {"unit"_L1, "mm"_L1}, {"type"_L1, "fixed"_L1},
                                {"size"_L1, 4}, {"active"_L1, true}, {"writable"_L1, true},
                                {"value"_L1, 23304601}, {"constraint"_L1, range}};
        auto actual = before;
        actual.insert("value"_L1, 23302468);
        QVERIFY(equivalentValue(before, actual));
        QVERIFY(sameCoordinateContext(QJsonObject{{"options"_L1, QJsonArray{before}}},
                                      QJsonObject{{"options"_L1, QJsonArray{actual}}}));
        actual.insert("value"_L1, 23302468 - 6553);
        QVERIFY(!equivalentValue(before, actual));
        actual = before;
        actual.remove("value"_L1);
        QVERIFY(!equivalentValue(before, actual));
    }

    void physicalProjection()
    {
        using Capture::Coordinate;
        using Capture::Unit;
        Capture::Geometry geometry{254.0, 127.0, {Coordinate{Unit::Millimeters, 2.5}, Coordinate{Unit::Millimeters, 10},
                                                  Coordinate{Unit::Millimeters, 82.5}, Coordinate{Unit::Millimeters, 70}}};
        ScanView view(ScanView::Kind::Preview);
        view.resize(790, 560);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto *canvas = view.findChild<ImageCanvas *>();
        const QRectF area(2.5, 10, 80, 60);
        view.setAreaContext(area, false);
        view.setAreaEditable(true);
        view.setPage(grayPage(800, 300, 180, geometry));
        QCOMPARE(canvas->physicalRaster(), area);
        QCOMPARE(canvas->viewportPoint(area.topLeft()), canvas->imageRect().topLeft());
        QCOMPARE(canvas->viewportPoint(area.bottomRight()), canvas->imageRect().bottomRight());
        QVERIFY(std::abs(canvas->imageRect().width() / canvas->imageRect().height() - 80.0 / 60) < 1e-8);
        const auto grab = [&](const QString &name) { return view.findChild<QWidget *>(name)->grab().toImage(); };
        const auto horizontal = grab(u"horizontalRuler"_s);
        const auto vertical = grab(u"verticalRuler"_s);

        const auto drag = [&](QPointF from, QPointF to) {
            const auto start = canvas->viewportPoint(from).toPoint();
            const auto end = canvas->viewportPoint(to).toPoint();
            QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, start);
            QTest::mouseMove(canvas->viewport(), end);
            QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, end);
        };
        drag({20, 20}, {55, 55});
        const auto drawn = view.selection();
        QVERIFY(drawn.isValid());
        drag(drawn.center(), drawn.center() + QPointF(3, 1));
        const auto moved = view.selection();
        QVERIFY(std::abs(moved.x() - drawn.x() - 3) < 0.35);
        QVERIFY(std::abs(moved.y() - drawn.y() - 1) < 0.35);
        drag(moved.topRight(), moved.topRight() + QPointF(5, -2));
        const auto resized = view.selection();
        QVERIFY(std::abs(resized.width() - moved.width() - 5) < 0.35);
        QVERIFY(std::abs(resized.height() - moved.height() - 2) < 0.35);

        view.findChild<QDoubleSpinBox *>(u"areaX"_s)->setValue(12.3456);
        QCOMPARE(view.selection().x(), 12.3456);
        auto *x = view.findChild<QDoubleSpinBox *>(u"areaX"_s);
        QCOMPARE(x->cleanText(), x->locale().toString(12.3456, 'f', 2));
        auto *zoom = view.findChild<QDoubleSpinBox *>(u"zoomPercent"_s);
        zoom->setValue(123.456789);
        QCOMPARE(zoom->cleanText(), zoom->locale().toString(123.456789, 'f', 2));
        QTest::keyClick(zoom, Qt::Key_Return);
        QCOMPARE(canvas->zoomPercent(), 123.456789);
        QTest::keyClick(x, Qt::Key_Return);
        QCOMPARE(view.selection().x(), 12.3456);
        const auto selected = view.selection();
        wheel(*canvas, canvas->imageRect().center(), {0, 120});
        canvas->actualPixels();
        canvas->setZoomPercent(340);
        canvas->horizontalScrollBar()->setValue(80);
        canvas->verticalScrollBar()->setValue(55);
        QCOMPARE(view.selection(), selected);
        QVERIFY(horizontal != grab(u"horizontalRuler"_s));
        QVERIFY(vertical != grab(u"verticalRuler"_s));
        QCOMPARE(canvas->physicalRaster(), area);

        view.setPage(grayPage(770, 300, 180, geometry));
        QVERIFY(!canvas->physicalRaster().isValid());
        QVERIFY(!x->isEnabled());
        QCOMPARE(view.selection(), selected);
    }

    void zoomPanAndViewState()
    {
        const auto page = grayPage(1000, 1000, 79, {300.0, 600.0, {}});
        QVERIFY(page);
        QTabWidget tabs;
        auto *preview = new ScanView(ScanView::Kind::Preview);
        auto *result = new ScanView(ScanView::Kind::Result);
        tabs.addTab(preview, u"Preview"_s);
        tabs.addTab(result, u"Result"_s);
        tabs.resize(730, 530);
        tabs.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tabs));
        preview->setPage(page);
        result->setPage(page);
        auto *canvas = preview->findChild<ImageCanvas *>();
        QVERIFY(canvas);
        QCOMPARE(canvas->imageRect().width() / canvas->imageRect().height(), 2.0);
        QVERIFY(canvas->imageRect().width() <= canvas->viewport()->width() + 0.001);
        auto *actual = preview->findChild<QToolButton *>(u"zoomActual"_s);
        auto *zoom = preview->findChild<QDoubleSpinBox *>(u"zoomPercent"_s);
        QVERIFY(actual && zoom);
        actual->click();
        const qreal dpr = canvas->viewport()->devicePixelRatioF();
        QCOMPARE(zoom->value(), 100.0);
        QVERIFY(qAbs(canvas->imageRect().width() * dpr - 1000) < .001);
        QVERIFY(qAbs(canvas->imageRect().height() * dpr - 1000) < .001);
        QVERIFY(qAbs(canvas->imageRect().x() * dpr - qRound(canvas->imageRect().x() * dpr)) < .001);
        const QPointF point(260, 145);
        const auto sourceBefore = (point - canvas->imageRect().topLeft()) / canvas->imageRect().width();
        wheel(*canvas, point, {0, 45});
        QVERIFY(zoom->value() > 100 && zoom->value() < 110);
        const auto sourceAfter = (point - canvas->imageRect().topLeft()) / canvas->imageRect().width();
        QVERIFY((sourceAfter - sourceBefore).manhattanLength() < 1e-8);

        zoom->setValue(210.25);
        const auto initial = canvas->imageRect().topLeft();
        const QPoint start(300, 180);
        const QPoint delta(72, 35);
        QTest::mousePress(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, start);
        QMouseEvent move(QEvent::MouseMove, start + delta, canvas->viewport()->mapToGlobal(start + delta),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(canvas->viewport(), &move);
        QTest::mouseRelease(canvas->viewport(), Qt::LeftButton, Qt::NoModifier, start + delta);
        QVERIFY((canvas->imageRect().topLeft() - initial - QPointF(delta)).manhattanLength() < .001);
        canvas->verticalScrollBar()->setValue(canvas->verticalScrollBar()->value() + 20);
        QVERIFY(canvas->imageRect().top() < initial.y() + delta.y());
        const QRectF moved = canvas->imageRect();

        tabs.setCurrentWidget(result);
        auto *other = result->findChild<ImageCanvas *>();
        auto *otherZoom = result->findChild<QDoubleSpinBox *>(u"zoomPercent"_s);
        QVERIFY(other && otherZoom);
        QCOMPARE(other->imageRect().width() / other->imageRect().height(), 2.0);
        otherZoom->setValue(150.0);
        tabs.setCurrentWidget(preview);
        QCOMPARE(zoom->value(), 210.25);
        QCOMPARE(canvas->imageRect(), moved);
        QTRY_COMPARE(viewportPixel(*canvas, point), QColor(79, 79, 79));
    }

    void nativePixels()
    {
        constexpr int width = 24;
        constexpr int height = 12;
        QByteArray scan(width * height, Qt::Uninitialized);
        for (int i = 0; i < scan.size(); ++i)
            scan[i] = char(i % 2 == 0 ? 37 : 212);
        const auto page = writePage(
            {ByteOrder::Unspecified, {}, {{Format::Gray, width, 8, width, height, true, scan.size()}}, scan.size()}, scan);
        QVERIFY(page);
        ImageCanvas canvas;
        canvas.resize(460, 360);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        canvas.setPage(page);
        canvas.actualPixels();
        const auto dpr = canvas.viewport()->devicePixelRatioF();
        if (qEnvironmentVariable("QT_SCALE_FACTOR") == "1.5"_L1)
            QCOMPARE(dpr, 1.5);
        const auto origin = (canvas.imageRect().topLeft() * dpr).toPoint();
        QTRY_COMPARE(canvas.viewport()->grab().toImage().pixelColor(origin), QColor(37, 37, 37));
        const auto shown = canvas.viewport()->grab().toImage();
        for (int x = 0; x < width; ++x) {
            const int gray = x % 2 == 0 ? 37 : 212;
            QCOMPARE(shown.pixelColor(origin + QPoint{x, height / 2}), QColor(gray, gray, gray));
        }
    }

    void largeAndObsoleteTiles()
    {
        ImageCanvas canvas;
        canvas.resize(760, 500);
        canvas.show();
        QVERIFY(QTest::qWaitForWindowExposed(&canvas));
        const auto point = QPointF(canvas.viewport()->width() / 2, canvas.viewport()->height() / 2);
        auto small = grayPage(1024, 1024, 18);
        QVERIFY(small);
        canvas.setPage(small);
        QTRY_COMPARE(viewportPixel(canvas, point), QColor(18, 18, 18));
        const qint64 initialRss = residentAnonymous();

        auto large = grayPage(16000, 8000, 209);
        QVERIFY(large && large->image().bytes > 120'000'000);
        const QString job = large->target().job;
        std::weak_ptr<const Capture::Page> old = large;
        canvas.setPage(std::move(large));
        QTRY_COMPARE(viewportPixel(canvas, point), QColor(209, 209, 209));
        QVERIFY(residentAnonymous() - initialRss < 32 * 1024 * 1024);

        QElapsedTimer responsiveness;
        responsiveness.start();
        QTimer timer;
        int ticks = 0;
        connect(&timer, &QTimer::timeout, &canvas, [&] { ++ticks; });
        timer.start(1);
        for (int i = 0; i < 40; ++i) {
            canvas.setZoomPercent((i % 5 + 1) * 82.75);
            QCoreApplication::processEvents();
        }
        QTRY_VERIFY_WITH_TIMEOUT(ticks > 0, 800);
        QVERIFY(responsiveness.elapsed() < 1000);
        canvas.setPage(small);
        canvas.actualPixels();
        QTRY_COMPARE(viewportPixel(canvas, point), QColor(18, 18, 18));
        QTRY_VERIFY(old.expired());
        QTRY_VERIFY(!containsJob(job));
        QTest::qWait(50);
        QCOMPARE(viewportPixel(canvas, point), QColor(18, 18, 18));
        canvas.setPage({});
        QVERIFY(!canvas.page());
    }

private:
    bool containsJob(const QString &name) const
    {
        QDirIterator entries(m_cache.path(), {name}, QDir::Dirs, QDirIterator::Subdirectories);
        return entries.hasNext();
    }

    QTemporaryDir m_cache{QDir::currentPath() + "/test-image-view-XXXXXX"_L1};
};

QTEST_MAIN(TestImageView)
#include "test-image-view.moc"
