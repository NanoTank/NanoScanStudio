// SPDX-License-Identifier: GPL-3.0-or-later
#include "multiscan.h"
#include "pagesamples.h"

#include <QColorSpace>
#include <QElapsedTimer>
#include <QTest>
#include <QThread>
#include <QThreadPool>

#include <cmath>
#include <numbers>
#include <random>

using namespace NanoScanStudio;

namespace {

constexpr int Width = 2101;
constexpr int Height = 355;

struct Scan
{
    double dx = 0;
    double dy = 0;
    int seed = 0;
    bool planar = false;
    bool defect = false;
    bool warped = false;
    bool blank = false;
    bool periodic = false;
};

double signal(double x, double y, int c)
{
    const double edge = 5600 * std::tanh((x - 116.7 - 0.13 * y) / 1.1);
    return 29500 + c * 4100 + edge + 4050 * std::sin(x * 0.13 + y * 0.21 + c * 0.3)
        + 3200 * std::cos(x * 0.19 - y * 0.25 + std::sin(y * 0.07))
        + 2300 * std::sin(0.00006 * x * x + 0.00022 * y * y + x * 0.041 - y * 0.05)
        + 1300 * std::sin(x * 0.47 - y * 0.35);
}

Capture::PageRef makePage(const Capture::JobStore &store, int width, int height,
                          const Scan &scan, const Capture::Geometry &geometry, const QByteArray &profile)
{
    Capture::Problem problem;
    const auto job = store.createJob(problem);
    if (!job)
        return {};
    auto writer = Capture::Writer::open(job->target(), problem);
    if (!writer)
        return {};
    const bool gray = profile.isEmpty() && !scan.planar;
    const int depth = gray ? 8 : 16;
    const int planes = scan.planar ? 3 : 1;
    const int components = gray || scan.planar ? 1 : 3;
    const int stride = width * components * (depth / 8) + 3;
    Capture::Image image{Capture::byteOrder(depth), geometry, {}, 0};
    QByteArray row(stride, '\0');
    // Capture permits any order of the three named planes.
    const std::array planeOrder{2, 0, 1};
    for (int plane = 0; plane < planes; ++plane) {
        const auto format = gray ? Capture::Format::Gray : !scan.planar ? Capture::Format::Rgb
            : Capture::Format(int(Capture::Format::Red) + planeOrder[plane]);
        std::mt19937 random(scan.seed + 27 * plane);
        std::normal_distribution noise(0.0, scan.seed == 0 ? 1.0 : 510.0);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                for (int c = 0; c < components; ++c) {
                    const double localX = scan.warped && y >= height / 2 ? scan.dx + 4 : scan.dx;
                    double value = scan.blank ? 28000 : signal(x - localX, y - scan.dy,
                                                               scan.planar ? planeOrder[plane] : c);
                    if (scan.periodic)
                        value = 28000 + 5200 * (std::cos(x * std::numbers::pi / 4) + std::cos(y * std::numbers::pi / 4));
                    if (scan.seed != 0)
                        value += noise(random);
                    if (scan.defect && x >= 81 && x < 97 && y >= 71 && y < 87)
                        value += 17000;
                    const auto sample = quint16(std::clamp(std::lround(value), 0L, 65535L));
                    const int index = x * components + c;
                    if (gray)
                        row[index] = char((sample + 128) / 257);
                    else if (image.byteOrder == Capture::ByteOrder::BigEndian)
                        qToBigEndian(sample, row.data() + index * 2);
                    else
                        qToLittleEndian(sample, row.data() + index * 2);
                }
            }
            if (writer->append(row).error != Capture::Error::None)
                return {};
        }
        const auto bytes = qint64(stride) * height;
        image.frames.push_back({format, width, depth, stride, height, plane == planes - 1, bytes});
        image.bytes += bytes;
    }
    if (writer->finish(image.bytes).error != Capture::Error::None)
        return {};
    writer.reset();
    return job->validate(Capture::encodeImage(image), profile).page;
}

std::vector<quint16> row16(const Capture::Page &page, int y)
{
    const auto &frame = page.image().frames.front();
    QByteArray bytes(frame.stride, Qt::Uninitialized);
    if (!PageSamples::readExactly(page, y * qint64(frame.stride), {bytes.data(), size_t(bytes.size())}))
        return {};
    const int channels = PageSamples::channels(frame);
    std::vector<quint16> row(size_t(frame.width) * channels);
    for (int x = 0; x < frame.width; ++x) {
        const auto *pixel = reinterpret_cast<const uchar *>(bytes.constData()) + PageSamples::byteOffset(frame, x);
        for (int c = 0; c < channels; ++c)
            row[x * channels + c] = PageSamples::nativeSample(pixel, frame, page.image().byteOrder, x, c);
    }
    return row;
}

} // namespace

class MultiScanTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        Capture::Problem problem;
        store = Capture::JobStore::create(problem);
        QVERIFY(store);
    }

    void knownShifts_data()
    {
        QTest::addColumn<int>("count");
        QTest::newRow("three") << 3;
        QTest::newRow("five") << 5;
    }

    void knownShifts()
    {
        QFETCH(int, count);
        const QByteArray profile = QColorSpace(QColorSpace::SRgb).iccProfile();
        QVERIFY(!profile.isEmpty());
        const Capture::Geometry geometry{1200, 1198, {Capture::Coordinate{Capture::Unit::Millimeters, 2.5}}};
        const std::array options{Scan{0, 0, 12}, Scan{4.52, 3.93, 34, true, true},
                                 Scan{-3.35, 2.41, 79}, Scan{1.36, 4.1, 21, true}, Scan{-2.45, 1.6, 48}};
        std::vector<Capture::PageRef> pages;
        for (int i = 0; i < count; ++i) {
            auto page = makePage(*store, Width, Height, options[i], geometry, profile);
            QVERIFY(page);
            pages.push_back(std::move(page));
        }
        auto task = MultiScan::start(pages, store);
        const auto result = task.result.result();
        QCOMPARE(result.error, MultiScan::Error::None);
        QVERIFY(result.page);
        QCOMPARE(task.status->progress.load(), 1000);
        QCOMPARE(result.reference, 0);
        for (int i = 1; i < count; ++i) {
            const auto &sample = result.samples[i];
            QCOMPARE(sample.alignment, MultiScan::Alignment::Registered);
            const auto distance = std::hypot(sample.dx - options[i].dx, sample.dy - options[i].dy);
            QVERIFY2(distance < 0.13, qPrintable(QStringLiteral("offset error %1 px").arg(distance)));
        }
        QCOMPARE(result.page->image().geometry, geometry);
        QCOMPARE(result.page->iccProfile(), profile);
        const auto &frame = result.page->image().frames.front();
        QCOMPARE(frame.depth, 16);
        QCOMPARE(frame.width, Width);
        QCOMPARE(frame.height(), Height);
        QVERIFY(result.coverage.left > 0 && result.coverage.right > 0 && result.coverage.bottom > 0);
        QCOMPARE(row16(*result.page, Height - 1), row16(*pages.front(), Height - 1));
        QVERIFY(result.rejectedMeasurements >= 200);

        double before = 0, after = 0;
        for (int y = 18; y < Height - 18; y += 3) {
            const auto single = row16(*pages.front(), y);
            const auto merged = row16(*result.page, y);
            QVERIFY(!single.empty() && !merged.empty());
            for (int x = 18; x < Width - 18; ++x) {
                for (int c = 0; c < 3; ++c) {
                    const double ideal = signal(x, y, c);
                    before += std::pow(single[3 * x + c] - ideal, 2);
                    after += std::pow(merged[3 * x + c] - ideal, 2);
                }
            }
        }
        QVERIFY(std::sqrt(after / before) < (count == 3 ? 0.67 : 0.55));
        // Compare contrast across an analytic edge, including the fractional resampling.
        const int y = 130;
        const int x = int(116.7 + 0.13 * y);
        const auto merged = row16(*result.page, y);
        const auto contrast = [&](int rowX) { return double(merged[(rowX + 2) * 3]) - merged[(rowX - 2) * 3]; };
        const double ideal = signal(x + 2, y, 0) - signal(x - 2, y, 0);
        QVERIFY(std::abs(contrast(x) / ideal - 1) < 0.1);
    }

    void rejectsLocallyWarpedCapture()
    {
        const Capture::Geometry geometry{300, 300, {}};
        const auto warped = makePage(*store, 554, 426, Scan{2, -2, 11, false, false, true}, geometry, {});
        const auto good = makePage(*store, 554, 426, Scan{}, geometry, {});
        const auto shifted = makePage(*store, 554, 426, Scan{-2.25, 2.5, 42}, geometry, {});
        QVERIFY(warped && good && shifted);
        const auto result = MultiScan::start({warped, good, shifted}, store).result.result();
        QCOMPARE(result.error, MultiScan::Error::None);
        QCOMPARE(result.reference, 1);
        QCOMPARE(result.samples[0].alignment, MultiScan::Alignment::LocallyInconsistent);
        QCOMPARE(result.samples[2].alignment, MultiScan::Alignment::Registered);
        QVERIFY(std::abs(result.samples[2].dx + 2.25) < 0.13);
        QVERIFY(std::abs(result.samples[2].dy - 2.5) < 0.13);
    }

    void rejectsUnverifiableAndIncompatibleInputs()
    {
        const Scan blank{0, 0, 0, false, false, false, true};
        const auto first = makePage(*store, 240, 240, blank, {}, {});
        const auto second = makePage(*store, 240, 240, blank, {}, {});
        const auto third = makePage(*store, 240, 240, blank, {}, {});
        const auto different = makePage(*store, 240, 240, blank, {301, 300, {}}, {});
        QVERIFY(first && second && third && different);
        const auto noTexture = MultiScan::start({first, second, third}, store).result.result();
        QCOMPARE(noTexture.error, MultiScan::Error::UnreliableAlignment);
        QVERIFY(!noTexture.page);
        QCOMPARE(MultiScan::start({first, second, different}, store).result.result().error,
                 MultiScan::Error::IncompatibleInputs);
        QCOMPARE(MultiScan::start({first, second, first}, store).result.result().error,
                 MultiScan::Error::IncompatibleInputs);
    }

    void rejectsAmbiguousRepeats()
    {
        Scan pattern;
        pattern.periodic = true;
        const auto first = makePage(*store, 240, 240, pattern, {}, {});
        const auto second = makePage(*store, 240, 240, pattern, {}, {});
        const auto third = makePage(*store, 240, 240, pattern, {}, {});
        QVERIFY(first && second && third);
        const auto result = MultiScan::start({first, second, third}, store).result.result();
        QCOMPARE(result.error, MultiScan::Error::UnreliableAlignment);
        QVERIFY(!result.page);
    }

    void cancellation()
    {
        const auto first = makePage(*store, 560, 440, Scan{}, {}, {});
        const auto second = makePage(*store, 560, 440, Scan{2.25, 1.9, 3}, {}, {});
        const auto third = makePage(*store, 560, 440, Scan{-3.25, 2.8, 7}, {}, {});
        QVERIFY(first && second && third);
        auto task = MultiScan::start({first, second, third}, store);
        QElapsedTimer timer;
        timer.start();
        while (task.status->progress.load() <= 350 && !task.result.isFinished() && timer.elapsed() < 3000)
            QThread::msleep(1);
        task.status->cancelled.store(true);
        const auto result = task.result.result();
        QCOMPARE(result.error, MultiScan::Error::Cancelled);
        QVERIFY(!result.page);
        QVERIFY(task.status->progress.load() < 1000);
    }

    void cleanupTestCase()
    {
        store.reset();
        QThreadPool::globalInstance()->waitForDone();
    }

private:
    std::shared_ptr<Capture::JobStore> store;
};

QTEST_GUILESS_MAIN(MultiScanTest)
#include "test-multiscan.moc"
