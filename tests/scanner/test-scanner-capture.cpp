// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannercontroller.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QProcess>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>

#include <sys/stat.h>
#include <unistd.h>

using NanoScanStudio::ScannerController;
namespace Device = NanoScanStudio::Device;
using namespace NanoScanStudio::Capture;
using namespace Qt::StringLiterals;

namespace {

using State = ScannerController::State;
using CaptureState = ScannerController::CaptureState;
using Failure = ScannerController::Failure;
constexpr int WaitMs = 5000;
constexpr auto RootName = "/io.github.nanotank.NanoScanStudio-active-jobs-v1"_L1;

struct ScopedEnv
{
    ScopedEnv(const char *variable, QByteArray value)
        : name(variable), previous(qEnvironmentVariableIsSet(name) ? std::optional(qgetenv(name)) : std::nullopt)
    {
        if (value.isNull())
            qunsetenv(name);
        else
            qputenv(name, value);
    }
    ~ScopedEnv()
    {
        if (previous)
            qputenv(name, *previous);
        else
            qunsetenv(name);
    }
    const char *name;
    std::optional<QByteArray> previous;
};

class PausedIo
{
public:
    PausedIo()
    {
        m_pool->setMaxThreadCount(1);
        m_pool->start([gate = m_gate] {
            gate->entered.release();
            gate->proceed.acquire();
        });
        entered = m_gate->entered.tryAcquire(1, WaitMs);
    }

    ~PausedIo()
    {
        m_gate->proceed.release();
        m_pool->setMaxThreadCount(m_previousLimit);
    }

    bool entered = false;

private:
    struct Gate
    {
        QSemaphore entered;
        QSemaphore proceed;
    };
    QThreadPool *m_pool = QThreadPool::globalInstance();
    int m_previousLimit = m_pool->maxThreadCount();
    std::shared_ptr<Gate> m_gate = std::make_shared<Gate>();
};

ScannerController::Options productionOptions(int inactivity = 2500)
{
    ScannerController::Options options{QStringLiteral(PRODUCTION_WORKER), {}};
    options.captureTimeoutMs = inactivity;
    return options;
}

struct Client
{
    explicit Client(ScannerController::Options options = productionOptions()) : controller(std::move(options)) {}

    bool open()
    {
        QSignalSpy changes(&controller, &ScannerController::stateChanged);
        QElapsedTimer time;
        time.start();
        if (!controller.start())
            return false;
        while (controller.state() != State::Ready && time.elapsed() < WaitMs) {
            if (!changes.wait(qMax(1, int(WaitMs - time.elapsed()))))
                return false;
        }
        return controller.state() == State::Ready && expectDevice(controller.openDevice(u"test:0"_s));
    }

    bool change(QLatin1StringView name, const QJsonValue &value)
    {
        const auto options = snapshot.data.value("options"_L1).toArray();
        for (const auto &item : options) {
            const auto option = item.toObject();
            if (option.value("name"_L1).toString() != name)
                continue;
            const Device::OptionReference ref{controller.sessionId(), snapshot.data.value("generation"_L1).toInt(),
                                              option.value("index"_L1).toInt(-1)};
            return expectDevice(controller.setOption(ref, Device::Action::Value, value));
        }
        return false;
    }

    bool expectDevice(std::optional<quint32> request)
    {
        if (!request || (deviceReplies.isEmpty() && !deviceReplies.wait(WaitMs)))
            return false;
        const auto event = deviceReplies.takeFirst();
        snapshot = event.at(1).value<Device::Reply>();
        return event.at(0).toUInt() == *request && snapshot.error == Device::Error::None && snapshot.connected;
    }

    std::optional<Result> takeResult(std::optional<quint64> request)
    {
        if (!request || (captures.isEmpty() && !captures.wait(WaitMs)))
            return std::nullopt;
        const auto event = captures.takeFirst();
        if (event.at(0).toULongLong() != *request)
            return std::nullopt;
        return event.at(1).value<Result>();
    }

    ScannerController controller;
    QSignalSpy deviceReplies{&controller, &ScannerController::deviceCompleted};
    QSignalSpy captures{&controller, &ScannerController::captureCompleted};
    Device::Reply snapshot{};
};

QString jobPath(const QString &root, const Target &target)
{
    return root + "/instance-"_L1 + target.instance + "/job-"_L1 + target.job;
}

int permissions(const QString &path)
{
    struct stat status{};
    return ::lstat(QFile::encodeName(path).constData(), &status) == 0 ? status.st_mode & 0777 : -1;
}

qint64 peakRssKiB(qint64 pid)
{
    if (pid <= 0)
        return -1;
    QFile status("/proc/"_L1 + QString::number(pid) + "/status"_L1);
    if (!status.open(QIODevice::ReadOnly))
        return -1;
    for (const auto &record : status.readAll().split('\n')) {
        const auto line = record.simplified().split(' ');
        if (line.size() == 3 && line.front() == "VmHWM:")
            return line.at(1).toLongLong();
    }
    return -1;
}

} // namespace

class TestScannerCapture : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        m_temp = std::make_unique<QTemporaryDir>(QDir::currentPath() + "/capture-test-XXXXXX"_L1);
        QVERIFY(m_temp->isValid());
        m_cache = std::make_unique<ScopedEnv>("XDG_CACHE_HOME", QFile::encodeName(m_temp->path()));
        m_sane = std::make_unique<ScopedEnv>("SANE_CONFIG_DIR", VIRTUAL_SANE_CONFIG);
    }

    void cleanup()
    {
        QThreadPool::globalInstance()->waitForDone();
        m_sane.reset();
        m_cache.reset();
        m_temp.reset();
    }

    void virtualBackend_data()
    {
        QTest::addColumn<int>("depth");
        QTest::addColumn<bool>("gray");
        QTest::addColumn<bool>("planes");
        QTest::addColumn<bool>("unknown");
        QTest::newRow("gray-1") << 1 << true << false << false;
        QTest::newRow("packed-rgb-8") << 8 << false << false << false;
        QTest::newRow("packed-rgb-16") << 16 << false << false << false;
        QTest::newRow("separate-brg-8") << 8 << false << true << false;
        QTest::newRow("unknown-height") << 8 << true << false << true;
    }

    void virtualBackend()
    {
        QFETCH(int, depth);
        QFETCH(bool, gray);
        QFETCH(bool, planes);
        QFETCH(bool, unknown);
        Client client;
        QVERIFY(client.open());
        if (gray)
            QVERIFY(client.change("mode"_L1, "Gray"_L1));
        QVERIFY(client.change("depth"_L1, depth));
        if (planes) {
            QVERIFY(client.change("three-pass"_L1, true));
            QVERIFY(client.change("three-pass-order"_L1, "BRG"_L1));
        }
        if (unknown)
            QVERIFY(client.change("hand-scanner"_L1, true));
        const auto result = client.takeResult(client.controller.capture());
        QVERIFY(result);
        QCOMPARE(result->problem.error, Error::None);
        QVERIFY(result->page);
        const auto &image = result->page->image();
        const auto &first = image.frames.front();
        QCOMPARE(image.frames.size(), planes ? 3u : 1u);
        QCOMPARE(first.format, planes ? Format::Blue : gray ? Format::Gray : Format::Rgb);
        QCOMPARE(first.depth, depth);
        QVERIFY(first.width > 0);
        QVERIFY(first.height() > 0);
        QCOMPARE(first.declaredHeight, unknown ? -1 : first.height());
        QVERIFY(first.stride >= first.sampleBytesPerRow());
        QCOMPARE(image.byteOrder, byteOrder(depth));
        QCOMPARE(image.geometry.xDpi.value_or(0), 50.0);
        QCOMPARE(image.geometry.yDpi.value_or(0), 50.0);
        if (!unknown) {
            QVERIFY(image.geometry.edges[2]);
            QCOMPARE(image.geometry.edges[2]->unit, Unit::Millimeters);
            QCOMPARE(image.geometry.edges[2]->value, 30.0);
        }
        if (planes) {
            QCOMPARE(image.frames.at(1).format, Format::Red);
            QCOMPARE(image.frames.at(2).format, Format::Green);
        }
        qint64 count = 0;
        for (const auto &frame : image.frames) {
            QCOMPARE(frame.height(), first.height());
            count += frame.stride * frame.height();
        }
        QCOMPARE(count, image.bytes);
        client.controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.state(), State::Stopped, WaitMs);
    }

    void sampleAndPackingPreservation_data()
    {
        QTest::addColumn<QByteArray>("scenario");
        QTest::newRow("native-16-bit-odd-read-blocks") << QByteArray("samples");
        QTest::newRow("byte-interleaved-1-bit-rgb-with-padding") << QByteArray("one-bit-rgb");
    }

    void sampleAndPackingPreservation()
    {
        QFETCH(QByteArray, scenario);
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", scenario);
        Client client;
        QVERIFY(client.open());
        const auto result = client.takeResult(client.controller.capture());
        QVERIFY(result && result->page);
        const auto &image = result->page->image();
        QCOMPARE(image.frames.size(), 1u);
        const auto &frame = image.frames.front();
        QCOMPARE(frame.format, Format::Rgb);
        QCOMPARE(frame.height(), 2);
        QByteArray received(image.bytes, Qt::Uninitialized);
        QCOMPARE(result->page->read(0, std::span(received.data(), size_t(received.size()))), image.bytes);
        if (scenario == "samples") {
            QCOMPARE(frame.depth, 16);
            const quint16 samples[]{1, 255, 258, 5069, 43781, 65535, 0, 32769, 32513, 256, 257, 65280,
                                    14853, 14854, 14855, 16419, 766, 314};
            QCOMPARE(received, QByteArray(reinterpret_cast<const char *>(samples), sizeof(samples)));
        } else {
            QCOMPARE(frame.depth, 1);
            QCOMPARE(frame.width, 9);
            QCOMPARE(frame.sampleBytesPerRow(), 6);
            QCOMPARE(frame.stride - frame.sampleBytesPerRow(), 2);
            QCOMPARE(received, QByteArray(16, char(0xa5)));
        }
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void acquisitionFailures_data()
    {
        QTest::addColumn<QByteArray>("scenario");
        QTest::addColumn<Error>("error");
        QTest::addColumn<Stage>("stage");
        const auto row = [](const char *name, Error error, Stage stage) {
            QTest::newRow(name) << QByteArray(name) << error << stage;
        };
        for (const auto *name : {"partial-row", "empty", "overlong", "invalid-read-count", "eof-with-data",
                                 "planes-different", "partial-once"})
            row(name, Error::InvalidData, Stage::Read);
        for (const auto *name : {"invalid-width", "invalid-height", "invalid-stride", "invalid-depth",
                                 "planes-duplicate", "planes-early-last"})
            row(name, Error::InvalidData, Stage::Parameters);
        row("planes-missing", Error::Backend, Stage::Start);
        row("invalid-size", Error::ResourceLimit, Stage::Parameters);
        row("disk-io", Error::Storage, Stage::Write);
        row("disk-space", Error::NoSpace, Stage::Write);
        row("disk-space-mid", Error::NoSpace, Stage::Write);
        row("disk-full", Error::NoSpace, Stage::Write);
        row("disk-quota", Error::Quota, Stage::Write);
        row("disk-short", Error::ShortWrite, Stage::Write);
        row("disk-sync", Error::Storage, Stage::Finalize);
    }

    void acquisitionFailures()
    {
        QFETCH(QByteArray, scenario);
        QFETCH(Error, error);
        QFETCH(Stage, stage);
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", scenario);
        Client client;
        QVERIFY(client.open());
        const auto result = client.takeResult(client.controller.capture());
        QVERIFY(result);
        QVERIFY(!result->page);
        QCOMPARE(result->problem.error, error);
        QCOMPARE(result->problem.stage, stage);
        QCOMPARE(result->problem.saneStatus.has_value(), error == Error::Backend);
        QCOMPARE(client.controller.state(), State::Ready);
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
        if (scenario == "partial-once") {
            const auto retry = client.takeResult(client.controller.capture());
            QVERIFY(retry && retry->page);
            QCOMPARE(retry->page->image().frames.front().height(), 2);
        }
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void completionGate_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<Failure>("failure");
        for (const auto *name : {"capture-missing", "capture-truncated", "capture-oversized",
                                 "capture-invalid-layout", "capture-writer-active"})
            QTest::newRow(name) << QString::fromLatin1(name) << Failure::None;
        QTest::newRow("valid-file-without-completion") << u"capture-no-completion"_s << Failure::UnexpectedExit;
        QTest::newRow("stale-request") << u"capture-stale"_s << Failure::ProtocolViolation;
        QTest::newRow("wrong-image-id") << u"capture-foreign"_s << Failure::ProtocolViolation;
    }

    void completionGate()
    {
        QFETCH(QString, scenario);
        QFETCH(Failure, failure);
        Client client({QStringLiteral(TEST_PEER), {scenario}});
        QVERIFY(client.open());
        const auto result = client.takeResult(client.controller.capture());
        QVERIFY(result);
        QVERIFY(!result->page);
        QCOMPARE(client.controller.failure(), failure);
        if (failure == Failure::None) {
            QCOMPARE(result->problem.error, Error::InvalidData);
            QCOMPARE(result->problem.stage, Stage::Validate);
        } else {
            QCOMPARE(result->problem.error, Error::Interrupted);
        }
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void responsiveProgressAndTimeout_data()
    {
        QTest::addColumn<bool>("stall");
        QTest::newRow("unknown-and-coalesced") << false;
        QTest::newRow("stall-after-bytes") << true;
    }

    void responsiveProgressAndTimeout()
    {
        QFETCH(bool, stall);
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", stall ? "stall" : "slow-unknown");
        Client client(productionOptions(stall ? 700 : 450));
        QVERIFY(client.open());
        QSignalSpy progress(&client.controller, &ScannerController::captureProgress);
        QSignalSpy pings(&client.controller, &ScannerController::pingCompleted);
        QElapsedTimer elapsed;
        elapsed.start();
        const auto request = client.controller.capture();
        QVERIFY(request);
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.captureState(), CaptureState::Acquiring, WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(!progress.isEmpty(), WaitMs);
        const auto ping = client.controller.ping();
        QVERIFY(ping);
        QTRY_VERIFY_WITH_TIMEOUT(!pings.isEmpty(), WaitMs);
        QCOMPARE(pings.takeFirst().at(0).toUInt(), *ping);
        QTimer heartbeats;
        connect(&heartbeats, &QTimer::timeout, &client.controller, [&] { client.controller.ping(); });
        if (stall)
            heartbeats.start(30);
        const auto result = client.takeResult(request);
        QVERIFY(result);
        if (stall) {
            QCOMPARE(client.controller.failure(), Failure::CaptureTimeout);
            QCOMPARE(result->problem.error, Error::Timeout);
            QVERIFY(!result->page);
            QCOMPARE(progress.size(), 1);
            QVERIFY(pings.size() >= 3);
            QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
        } else {
            QVERIFY(result->page);
            QVERIFY(elapsed.elapsed() > 450);
            QCOMPARE(result->page->image().frames.front().height(), 15);
            QVERIFY(progress.size() >= 1 && progress.size() <= 4);
            qint64 bytes = 0;
            for (const auto &event : progress) {
                QCOMPARE(event.at(0).toULongLong(), *request);
                const auto update = event.at(1).value<Progress>();
                QVERIFY(!update.total);
                QVERIFY(update.bytes > bytes);
                bytes = update.bytes;
            }
        }
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void cooperativeCancel_data()
    {
        QTest::addColumn<QByteArray>("scenario");
        QTest::newRow("blocked-start") << QByteArray("cancel-start");
        QTest::newRow("blocked-read-after-bytes") << QByteArray("cancel-read");
        QTest::newRow("next-plane") << QByteArray("planes-cancel");
    }

    void cooperativeCancel()
    {
        QFETCH(QByteArray, scenario);
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", scenario);
        Client client;
        QVERIFY(client.open());
        const auto session = client.controller.sessionId();
        const auto request = client.controller.capture();
        QVERIFY(request);
        QTRY_VERIFY_WITH_TIMEOUT(marked("driver-waiting"_L1), WaitMs);
        QVERIFY(client.controller.cancelCapture());
        QCOMPARE(client.controller.captureState(), CaptureState::Cancelling);
        QVERIFY(client.controller.cancelCapture());
        QVERIFY(!client.controller.capture());
        const auto result = client.takeResult(request);
        QVERIFY(result && !result->page);
        QCOMPARE(result->problem.error, Error::Cancelled);
        QVERIFY(marked("cancel-returned"_L1));
        QCOMPARE(client.controller.sessionId(), session);
        QCOMPARE(client.controller.deviceState(), ScannerController::DeviceState::Connected);
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
        const auto next = client.takeResult(client.controller.capture());
        QVERIFY(next && next->page);
        QVERIFY(client.captures.isEmpty());
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void cancelsVirtualDuringTransfer()
    {
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", "virtual-paced");
        Client client;
        QVERIFY(client.open());
        QSignalSpy progress(&client.controller, &ScannerController::captureProgress);
        bool accepted = false;
        connect(&client.controller, &ScannerController::captureProgress, this, [&] {
            if (!accepted)
                accepted = client.controller.cancelCapture();
        });
        const auto result = client.takeResult(client.controller.capture());
        QVERIFY(accepted && !progress.isEmpty());
        QVERIFY(result && !result->page);
        QCOMPARE(result->problem.error, Error::Cancelled);
        QCOMPARE(client.controller.deviceState(), ScannerController::DeviceState::Connected);
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void localCancellationAndTimeout_data()
    {
        QTest::addColumn<bool>("validating");
        QTest::addColumn<bool>("timeout");
        QTest::newRow("preparation-cancel") << false << false;
        QTest::newRow("preparation-timeout") << false << true;
        QTest::newRow("validation-cancel") << true << false;
        QTest::newRow("validation-timeout") << true << true;
    }

    void localCancellationAndTimeout()
    {
        QFETCH(bool, validating);
        QFETCH(bool, timeout);
        auto options = productionOptions();
        options.preparationTimeoutMs = 350;
        options.validationTimeoutMs = 350;
        Client client(options);
        QVERIFY(client.open());
        std::unique_ptr<PausedIo> pause;
        if (!validating)
            pause = std::make_unique<PausedIo>();
        connect(&client.controller, &ScannerController::captureStateChanged, this, [&](CaptureState phase) {
            if (validating && phase == CaptureState::Acquiring)
                pause = std::make_unique<PausedIo>();
        });
        const auto request = client.controller.capture();
        QVERIFY(request);
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.captureState(),
                                  validating ? CaptureState::Validating : CaptureState::Preparing, WaitMs);
        QVERIFY(pause && pause->entered);
        QSignalSpy pings(&client.controller, &ScannerController::pingCompleted);
        QVERIFY(client.controller.ping());
        QVERIFY(pings.wait(WaitMs));
        if (!timeout)
            QVERIFY(client.controller.cancelCapture());
        const auto result = client.takeResult(request);
        QVERIFY(result && !result->page);
        QCOMPARE(result->problem.error, timeout ? Error::Timeout : Error::Cancelled);
        QCOMPARE(result->problem.stage, validating ? Stage::Validate : Stage::Prepare);
        QCOMPARE(client.controller.state(), State::Ready);
        QCOMPARE(client.controller.captureState(), CaptureState::Idle);
        pause.reset();
        QThreadPool::globalInstance()->waitForDone();
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
        QCOMPARE(client.captures.size(), 0);
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void lateSuccessAfterCancel()
    {
        Client client({QStringLiteral(TEST_PEER), {u"capture-late-success"_s}});
        QVERIFY(client.open());
        const auto request = client.controller.capture();
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.captureState(), CaptureState::Acquiring, WaitMs);
        QVERIFY(client.controller.cancelCapture());
        const auto result = client.takeResult(request);
        QVERIFY(result && !result->page);
        QCOMPARE(result->problem.error, Error::Cancelled);
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
        QCOMPARE(client.captures.size(), 0);
        client.controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.state(), State::Stopped, WaitMs);
    }

    void recoveryAfterEscalation_data()
    {
        QTest::addColumn<QByteArray>("scenario");
        QTest::newRow("ignored-cancel-and-terminate") << QByteArray("ignored-cancel");
        QTest::newRow("blocked-sane-cancel") << QByteArray("blocked-cancel");
        QTest::newRow("worker-crash") << QByteArray("capture-crash");
    }

    void recoveryAfterEscalation()
    {
        QFETCH(QByteArray, scenario);
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", scenario);
        auto options = productionOptions();
        options.cancellationGraceMs = 350;
        options.terminateGraceMs = 300;
        Client client(options);
        QVERIFY(client.open());
        const auto session = client.controller.sessionId();
        auto *worker = client.controller.findChild<QProcess *>();
        QVERIFY(worker && worker->processId() > 0);
        const qint64 oldPid = worker->processId();
        QSignalSpy exits(worker, &QProcess::finished);
        QSignalSpy settled(&client.controller, &ScannerController::settled);
        bool reconnectAccepted = false;
        connect(&client.controller, &ScannerController::stateChanged, this, [&](State state) {
            if (state == State::Failed) {
                if (scenario == "ignored-cancel") {
                    QCOMPARE(worker->processId(), oldPid);
                    QVERIFY(marked("cancel-ignored"_L1));
                    QVERIFY(!client.controller.isSettled());
                    QVERIFY(!client.controller.start());
                }
                reconnectAccepted = client.controller.reconnect();
            } else if (state == State::Starting) {
                QCOMPARE(exits.size(), 1);
                QCOMPARE(settled.size(), 1);
            }
        });
        // The current worker retains its fixture. Its replacement opens the
        // virtual device directly, and the fixture fails any discovery call.
        const ScopedEnv reopen("NANOSCAN_CAPTURE_FIXTURE", "direct-only");
        const auto request = client.controller.capture();
        QVERIFY(request);
        if (scenario != "capture-crash") {
            QTRY_VERIFY_WITH_TIMEOUT(marked("driver-waiting"_L1), WaitMs);
            QVERIFY(client.controller.cancelCapture());
            QVERIFY(client.controller.ping());
        }
        const auto result = client.takeResult(request);
        QVERIFY(result && !result->page);
        QCOMPARE(result->problem.error, scenario == "capture-crash" ? Error::Interrupted : Error::Cancelled);
        QVERIFY(reconnectAccepted);
        QTRY_VERIFY_WITH_TIMEOUT(!client.deviceReplies.isEmpty(), WaitMs);
        const auto reopened = client.deviceReplies.takeFirst().at(1).value<Device::Reply>();
        QCOMPARE(reopened.error, Device::Error::None);
        QVERIFY(reopened.connected);
        QVERIFY(!reopened.data.value("options"_L1).toArray().isEmpty());
        QVERIFY(client.controller.sessionId() != session);
        QVERIFY(!client.controller.setOption({session, 1, 0}, Device::Action::Value, 0));
        QCOMPARE(client.controller.captureState(), CaptureState::Idle);
        QVERIFY(client.captures.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
        const auto next = client.takeResult(client.controller.capture());
        QVERIFY(next && next->page);
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void disconnectedDeviceCanRemainUnavailable()
    {
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", "device-lost");
        Client client;
        QVERIFY(client.open());
        auto prior = client.takeResult(client.controller.capture());
        QVERIFY(prior && prior->page);
        std::array<char, 16> before{};
        QCOMPARE(prior->page->read(0, before), before.size());
        const auto result = client.takeResult(client.controller.capture());
        QVERIFY(result && !result->page);
        QVERIFY(requiresReconnect(result->problem));
        QCOMPARE(client.controller.deviceState(), ScannerController::DeviceState::Disconnected);
        QVERIFY(!client.controller.capture());
        const ScopedEnv unavailable("NANOSCAN_CAPTURE_FIXTURE", "unreachable");
        QVERIFY(client.controller.reconnect());
        QTRY_VERIFY_WITH_TIMEOUT(!client.deviceReplies.isEmpty(), WaitMs);
        const auto failed = client.deviceReplies.takeFirst().at(1).value<Device::Reply>();
        QCOMPARE(failed.error, Device::Error::DeviceUnavailable);
        QCOMPARE(client.controller.state(), State::Ready);
        QCOMPARE(client.controller.deviceState(), ScannerController::DeviceState::Disconnected);
        QVERIFY(!client.controller.capture());
        const ScopedEnv available("NANOSCAN_CAPTURE_FIXTURE", "direct-only");
        QVERIFY(client.controller.reconnect());
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.deviceState(), ScannerController::DeviceState::Connected, WaitMs);
        QVERIFY(client.captures.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 1, WaitMs);
        std::array<char, 16> after{};
        QCOMPARE(prior->page->read(0, after), after.size());
        QCOMPARE(before, after);
        prior.reset();
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
        client.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
    }

    void boundedMemory()
    {
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        std::array<qint64, 2> peaks{};
        std::array<qint64, 2> controllerPeaks{};
        for (size_t i = 0; i < peaks.size(); ++i) {
            const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", i ? "memory-large" : "memory-small");
            Client client;
            QVERIFY(client.open());
            const auto result = client.takeResult(client.controller.capture());
            QVERIFY(result && result->page);
            QCOMPARE(result->page->image().bytes, i ? 64 * 1024 * 1024 : 1024 * 1024);
            const auto *worker = client.controller.findChild<QProcess *>();
            QVERIFY(worker);
            peaks[i] = peakRssKiB(worker->processId());
            QVERIFY(peaks[i] > 0);
            controllerPeaks[i] = peakRssKiB(::getpid());
            QVERIFY(controllerPeaks[i] > 0);
            client.controller.stop();
            QTRY_VERIFY_WITH_TIMEOUT(client.controller.isSettled(), WaitMs);
        }
        qInfo("Peak RSS for 1 MiB and 64 MiB captures, worker %lld and %lld KiB, controller %lld and %lld KiB",
              static_cast<long long>(peaks[0]), static_cast<long long>(peaks[1]),
              static_cast<long long>(controllerPeaks[0]), static_cast<long long>(controllerPeaks[1]));
        QVERIFY(peaks[1] - peaks[0] < 8 * 1024);
        QVERIFY(controllerPeaks[1] - controllerPeaks[0] < 8 * 1024);
    }

    void stopDiscardsCurrentCapture()
    {
        const ScopedEnv preload("LD_PRELOAD", CAPTURE_FIXTURE);
        const ScopedEnv fixture("NANOSCAN_CAPTURE_FIXTURE", "slow-unknown");
        Client client;
        QVERIFY(client.open());
        QSignalSpy progress(&client.controller, &ScannerController::captureProgress);
        const auto request = client.controller.capture();
        QVERIFY(request);
        QTRY_VERIFY_WITH_TIMEOUT(!progress.isEmpty(), WaitMs);
        client.controller.stop();
        const auto result = client.takeResult(request);
        QVERIFY(result);
        QVERIFY(!result->page);
        QCOMPARE(result->problem.error, Error::Interrupted);
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.state(), State::Stopped, WaitMs);
        QTRY_COMPARE_WITH_TIMEOUT(jobCount(), 0, WaitMs);
    }

    void activeAndStaleJobs()
    {
        Client first;
        QVERIFY(first.open());
        auto result = first.takeResult(first.controller.capture());
        QVERIFY(result && result->page);
        const auto root = m_temp->path() + RootName;
        const auto stored = jobPath(root, result->page->target());
        QCOMPARE(permissions(root), 0700);
        QCOMPARE(permissions(QFileInfo(stored).path()), 0700);
        QCOMPARE(permissions(stored), 0700);
        QCOMPARE(permissions(stored + "/source.raw"_L1), 0400);

        const auto stale = root + "/instance-"_L1 + QString(32, u'a');
        const auto oldJob = stale + "/job-"_L1 + QString(32, u'b');
        QVERIFY(::mkdir(QFile::encodeName(stale).constData(), 0700) == 0);
        QVERIFY(::mkdir(QFile::encodeName(oldJob).constData(), 0700) == 0);
        QFile partial(oldJob + "/source.part"_L1);
        QVERIFY(partial.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner | QFile::WriteOwner));
        QVERIFY(partial.write("discardable") > 0);
        partial.close();
        const auto unrelated = root + "/unrelated"_L1;
        QVERIFY(QDir().mkdir(unrelated));
        const auto fake = root + "/instance-"_L1 + QString(32, u'c');
        QVERIFY(QFile::link(unrelated, fake));

        Client second;
        QVERIFY(second.open());
        const auto other = second.takeResult(second.controller.capture());
        QVERIFY(other && other->page);
        QVERIFY(result->page->target().instance != other->page->target().instance);
        QVERIFY(result->page->target().image != other->page->target().image);
        QVERIFY(!QFileInfo::exists(stale));
        QVERIFY(QFileInfo(fake).isSymLink());
        QVERIFY(QFileInfo::exists(unrelated));

        first.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(first.controller.isSettled(), WaitMs);
        QVERIFY(QFileInfo::exists(stored + "/source.raw"_L1));
        result.reset();
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(stored), WaitMs);
        second.controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(second.controller.isSettled(), WaitMs);
    }

    void workerLeaseAndSafePaths()
    {
        Problem problem;
        auto store = JobStore::create(problem);
        QVERIFY(store);
        auto job = store->createJob(problem);
        QVERIFY(job);
        const auto root = m_temp->path() + RootName;
        const auto target = job->target();
        const auto path = jobPath(root, target);
        const Image metadata{ByteOrder::Unspecified, {}, {{Format::Gray, 1, 8, 1, 1, true, 1}}, 1};

        auto traversal = target;
        traversal.job = u"../outside"_s;
        QVERIFY(!Writer::open(traversal, problem));
        QCOMPARE(problem.error, Error::InvalidData);
        const auto external = m_temp->path() + "/original"_L1;
        QFile file(external);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFile::ReadOwner));
        QCOMPARE(file.write("x"), 1);
        file.close();
        const auto raw = path + "/source.raw"_L1;
        QVERIFY(QFile::link(external, raw));
        QVERIFY(!job->validate(encodeImage(metadata)).page);
        QVERIFY(QFile::remove(raw));
        QVERIFY(::link(QFile::encodeName(external).constData(), QFile::encodeName(raw).constData()) == 0);
        QVERIFY(!job->validate(encodeImage(metadata)).page);
        QVERIFY(QFile::remove(raw));

        // Use a fresh job so its validation lock doesn't interfere with the test writer.
        job = store->createJob(problem);
        QVERIFY(job);
        auto writer = Writer::open(job->target(), problem);
        QVERIFY(writer);
        const auto live = jobPath(root, job->target());
        QCOMPARE(permissions(live + "/source.part"_L1), 0600);
        job.reset();
        store.reset();
        QThreadPool::globalInstance()->waitForDone();
        auto other = JobStore::create(problem);
        QVERIFY(other);
        QVERIFY(QFileInfo::exists(live + "/source.part"_L1));
        writer.reset();
        auto after = JobStore::create(problem);
        QVERIFY(after);
        QVERIFY(!QFileInfo::exists(live));
        QVERIFY(QFileInfo::exists(external));
    }

    void rejectsSymlinkRoot()
    {
        const auto root = m_temp->path() + RootName;
        const auto external = m_temp->path() + "/original"_L1;
        QVERIFY(::mkdir(QFile::encodeName(external).constData(), 0700) == 0);
        QVERIFY(QFile::link(external, root));
        Client client;
        QVERIFY(client.open());
        const auto result = client.takeResult(client.controller.capture());
        QVERIFY(result);
        QVERIFY(!result->page);
        QCOMPARE(result->problem.error, Error::Storage);
        QCOMPARE(result->problem.stage, Stage::Prepare);
        QVERIFY(QDir(external).isEmpty());
        client.controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(client.controller.state(), State::Stopped, WaitMs);
    }

private:
    bool marked(QLatin1StringView marker) const
    {
        return QFileInfo::exists(m_temp->path() + u'/' + marker);
    }

    int jobCount() const
    {
        const QDir root(m_temp->path() + RootName);
        int count = 0;
        for (const auto &instance : root.entryList({"instance-*"_L1}, QDir::Dirs | QDir::NoSymLinks))
            count += QDir(root.filePath(instance)).entryList({"job-*"_L1}, QDir::Dirs | QDir::NoSymLinks).size();
        return count;
    }

    std::unique_ptr<QTemporaryDir> m_temp;
    std::unique_ptr<ScopedEnv> m_cache;
    std::unique_ptr<ScopedEnv> m_sane;
};

QTEST_GUILESS_MAIN(TestScannerCapture)
#include "test-scanner-capture.moc"
