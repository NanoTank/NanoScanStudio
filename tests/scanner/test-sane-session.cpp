// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannercontroller.h"

#include <QElapsedTimer>
#include <QJsonArray>
#include <QtTest>

#include <cstring>
#include <tuple>

using NanoScanStudio::ScannerController;
using namespace NanoScanStudio::Device;
using namespace Qt::StringLiterals;

namespace {

using State = ScannerController::State;
using DeviceState = ScannerController::DeviceState;
using Failure = ScannerController::Failure;
constexpr int WaitMs = 4000;

ScannerController::Options options()
{
    return {QStringLiteral(PRODUCTION_WORKER), {}};
}

struct TestBackend
{
    explicit TestBackend(const char *scenario)
    {
        qputenv("LD_PRELOAD", SANE_FIXTURE);
        qputenv("NANOSCAN_SANE_FIXTURE", scenario);
    }
    ~TestBackend()
    {
        qputenv("LD_PRELOAD", previousPreload);
        qputenv("NANOSCAN_SANE_FIXTURE", previousFixture);
    }
    QByteArray previousPreload = qgetenv("LD_PRELOAD");
    QByteArray previousFixture = qgetenv("NANOSCAN_SANE_FIXTURE");
};

class Replies : public QSignalSpy
{
public:
    explicit Replies(ScannerController &controller)
        : QSignalSpy(&controller, &ScannerController::deviceCompleted)
    {
    }

    std::optional<Reply> expect(std::optional<quint32> request, int timeout = WaitMs)
    {
        if (!request || (isEmpty() && !wait(timeout)))
            return std::nullopt;
        const auto result = takeFirst();
        if (result.at(0).toUInt() != *request)
            return std::nullopt;
        return result.at(1).value<Reply>();
    }
};

QJsonObject option(const Reply &reply, QLatin1StringView name)
{
    const auto records = reply.data.value("options"_L1).toArray();
    for (const auto &entry : records) {
        const auto descriptor = entry.toObject();
        if (descriptor.value("name"_L1).toString() == name)
            return descriptor;
    }
    return {};
}

OptionReference reference(const ScannerController &controller, const Reply &snapshot, QLatin1StringView name)
{
    return {controller.sessionId(), snapshot.data.value("generation"_L1).toInt(),
            option(snapshot, name).value("index"_L1).toInt(-1)};
}

int hardwareCheck()
{
    ScannerController controller(options());
    QSignalSpy states(&controller, &ScannerController::stateChanged);
    Replies replies(controller);
    if (!controller.start())
        return 2;
    QElapsedTimer time;
    time.start();
    while (controller.state() != State::Ready && time.elapsed() < WaitMs)
        states.wait(WaitMs - time.elapsed());
    if (controller.state() != State::Ready)
        return 2;
    const auto devices = replies.expect(controller.discoverDevices(), 35000);
    if (!devices || devices->error != Error::None) {
        qInfo("Physical device enumeration unavailable, error category %d, SANE status %d",
              devices ? static_cast<int>(devices->error) : -1,
              devices ? devices->saneStatus.value_or(-1) : -1);
        return 3;
    }
    QString id;
    QString fallback;
    const auto entries = devices->data.value("devices"_L1).toArray();
    for (const auto &entry : entries) {
        const auto device = entry.toObject();
        const auto candidate = device.value("id"_L1).toString();
        const auto type = device.value("type"_L1).toString();
        if (candidate.isEmpty() || candidate.startsWith("test:"_L1)
            || type.contains("camera"_L1, Qt::CaseInsensitive) || type.contains("video"_L1, Qt::CaseInsensitive))
            continue;
        if (fallback.isEmpty())
            fallback = candidate;
        if (type.contains("scanner"_L1, Qt::CaseInsensitive)) {
            id = candidate;
            break;
        }
    }
    if (id.isEmpty())
        id = fallback;
    if (id.isEmpty()) {
        qInfo("No physical scanner available (%lld SANE entries)", static_cast<long long>(entries.size()));
        return 77;
    }
    const auto opened = replies.expect(controller.openDevice(id), 47000);
    const auto descriptors = opened ? opened->data.value("options"_L1).toArray() : QJsonArray{};
    if (!opened || opened->error != Error::None || descriptors.isEmpty()) {
        qInfo("Physical device open or options unavailable, error category %d, SANE status %d",
              opened ? static_cast<int>(opened->error) : -1,
              opened ? opened->saneStatus.value_or(-1) : -1);
        return 4;
    }
    int readable = 0;
    int geometry = 0;
    for (const auto &entry : descriptors) {
        const auto record = entry.toObject();
        readable += record.contains("value"_L1);
        const auto unit = record.value("unit"_L1).toString();
        geometry += unit == "mm"_L1 || unit == "dpi"_L1;
    }
    const auto closed = replies.expect(controller.closeDevice(), 17000);
    if (!closed || closed->error != Error::None || closed->connected)
        return 5;
    qInfo("Physical read-only session passed: %lld descriptors, %d current values, %d with mm or DPI units",
          static_cast<long long>(descriptors.size()), readable, geometry);
    controller.stop();
    QElapsedTimer stopTime;
    stopTime.start();
    while (!controller.isSettled() && stopTime.elapsed() < WaitMs)
        states.wait(WaitMs - stopTime.elapsed());
    if (controller.state() != State::Stopped) {
        qInfo("Worker shutdown not confirmed, process state %d, failure category %d",
              static_cast<int>(controller.state()), static_cast<int>(controller.failure()));
        return 6;
    }
    return 0;
}

} // namespace

class TestSaneSession : public QObject
{
    Q_OBJECT

private slots:
    void explicitDiscovery()
    {
        ScannerController controller(options());
        Replies replies(controller);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        QCOMPARE(controller.deviceState(), DeviceState::Disconnected);
        QVERIFY(replies.isEmpty());
        const auto response = replies.expect(controller.discoverDevices());
        QVERIFY(response.has_value());
        QCOMPARE(response->error, Error::None);
        QVERIFY(!response->connected);
        const auto devices = response->data.value("devices"_L1).toArray();
        QCOMPARE(devices.size(), 2);
        QCOMPARE(devices.at(0).toObject().value("id"_L1).toString(), u"test:0"_s);
        controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Stopped, WaitMs);
    }

    void openWithoutDiscoveryAndClose()
    {
        TestBackend backend("reject-discovery");
        ScannerController controller(options());
        Replies replies(controller);
        QSignalSpy states(&controller, &ScannerController::deviceStateChanged);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        const auto first = replies.expect(controller.openDevice(u"test:0"_s));
        QVERIFY(first.has_value());
        QCOMPARE(first->error, Error::None);
        QVERIFY(first->connected);
        QCOMPARE(states.size(), 3);
        QCOMPARE(states.at(0).at(0).value<DeviceState>(), DeviceState::Connecting);
        QCOMPARE(states.at(1).at(0).value<DeviceState>(), DeviceState::InitializingOptions);
        QCOMPARE(states.at(2).at(0).value<DeviceState>(), DeviceState::Connected);
        const auto geometry = option(*first, "tl-x"_L1);
        QCOMPARE(geometry.value("type"_L1).toString(), u"fixed"_s);
        QCOMPARE(geometry.value("unit"_L1).toString(), u"mm"_s);
        QCOMPARE(geometry.value("constraint"_L1).toObject().value("kind"_L1).toString(), u"range"_s);
        QCOMPARE(option(*first, "resolution"_L1).value("unit"_L1).toString(), u"dpi"_s);

        const auto attempt = replies.expect(controller.discoverDevices());
        QVERIFY(attempt.has_value());
        QCOMPARE(attempt->error, Error::BackendError);
        QCOMPARE(attempt->saneStatus.value_or(-1), 9);
        QVERIFY(attempt->connected);
        const auto closed = replies.expect(controller.closeDevice());
        QVERIFY(closed.has_value());
        QCOMPARE(closed->error, Error::None);
        QCOMPARE(controller.deviceState(), DeviceState::Disconnected);
        QVERIFY(!controller.listOptions());

        const auto offline = replies.expect(controller.openDevice(u"no-such-backend:0"_s));
        QVERIFY(offline.has_value());
        QCOMPARE(offline->error, Error::DeviceUnavailable);
        QCOMPARE(offline->saneStatus.value_or(-1), 4);
        QCOMPARE(controller.deviceState(), DeviceState::Disconnected);
        controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Stopped, WaitMs);
    }

    void dependenciesAndReadBack()
    {
        ScannerController controller(options());
        Replies replies(controller);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        const auto initial = replies.expect(controller.openDevice(u"test:0"_s));
        QVERIFY(initial.has_value());
        QCOMPARE(initial->error, Error::None);
        auto current = *initial;
        const auto limiter = reference(controller, current, "read-limit"_L1);
        const auto disabled = reference(controller, current, "read-limit-size"_L1);
        const auto readOnly = reference(controller, current, "bool-soft-detect"_L1);
        const auto badIndex = OptionReference{controller.sessionId(), limiter.generation, 99999};
        for (const auto &[ref, value, error] : {
                 std::tuple{disabled, QJsonValue(64), Error::Inactive},
                 std::tuple{readOnly, QJsonValue(true), Error::ReadOnly},
                 std::tuple{badIndex, QJsonValue(true), Error::InvalidOption},
                 std::tuple{limiter, QJsonValue(u"not-bool"_s), Error::InvalidValue}}) {
            const auto response = replies.expect(controller.setOption(ref, Action::Value, value));
            QVERIFY(response.has_value());
            QCOMPARE(response->error, error);
            QVERIFY(!response->saneStatus);
        }
        const auto enabled = replies.expect(controller.setOption(limiter, Action::Value, true));
        QVERIFY(enabled.has_value());
        QCOMPARE(enabled->error, Error::None);
        QCOMPARE(enabled->data.value("change"_L1).toObject().value("accepted"_L1).toBool(), true);
        QVERIFY(enabled->data.value("change"_L1).toObject().value("reload-options"_L1).toBool());
        QVERIFY(option(*enabled, "read-limit-size"_L1).value("active"_L1).toBool());
        QVERIFY(enabled->data.value("generation"_L1).toInt() > limiter.generation);

        const auto stale = replies.expect(controller.setOption(limiter, Action::Value, false));
        QVERIFY(stale.has_value());
        QCOMPARE(stale->error, Error::StaleGeneration);
        const auto inexact = replies.expect(
            controller.setOption(reference(controller, *enabled, "int-inexact"_L1), Action::Value, 111));
        QVERIFY(inexact.has_value());
        QCOMPARE(inexact->error, Error::None);
        const auto adjustment = inexact->data.value("change"_L1).toObject();
        QVERIFY(adjustment.value("inexact"_L1).toBool());
        QCOMPARE(adjustment.value("requested"_L1).toInt(), 111);
        QVERIFY(adjustment.value("accepted"_L1).toInt() != 111);
        QCOMPARE(adjustment.value("accepted"_L1), adjustment.value("returned"_L1));

        const auto oldRevision = inexact->data.value("parameter-revision"_L1).toInt();
        const auto dpi = replies.expect(
            controller.setOption(reference(controller, *inexact, "resolution"_L1), Action::Value, 75 * 65536));
        QVERIFY(dpi.has_value());
        QCOMPARE(dpi->error, Error::None);
        QVERIFY(dpi->data.value("change"_L1).toObject().value("reload-params"_L1).toBool());
        QVERIFY(dpi->data.value("parameter-revision"_L1).toInt() > oldRevision);

        const auto button = replies.expect(
            controller.setOption(reference(controller, *dpi, "button"_L1), Action::Activate));
        QVERIFY(button.has_value());
        QCOMPARE(button->error, Error::None);
        const auto autoOption = option(*button, "bool-soft-select-soft-detect-auto"_L1);
        QVERIFY(autoOption.value("automatic"_L1).toBool());
        const auto automatic = replies.expect(controller.setOption(
            reference(controller, *button, "bool-soft-select-soft-detect-auto"_L1), Action::Automatic));
        QVERIFY(automatic.has_value());
        QVERIFY(automatic->saneStatus.has_value());
        const auto refreshed = replies.expect(controller.listOptions());
        QVERIFY(refreshed.has_value());
        QCOMPARE(refreshed->error, Error::None);
        const auto renewed = reference(controller, *refreshed, "read-limit"_L1);
        const auto closed = replies.expect(controller.closeDevice());
        QVERIFY(closed && !closed->connected);
        const auto reopened = replies.expect(controller.openDevice(u"test:0"_s));
        QVERIFY(reopened && reopened->connected);
        QVERIFY(reopened->data.value("generation"_L1).toInt() > renewed.generation);
        const auto oldDevice = replies.expect(controller.setOption(renewed, Action::Value, false));
        QVERIFY(oldDevice && oldDevice->error == Error::StaleGeneration);
        controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Stopped, WaitMs);
    }

    void multipartArrayReadAndWrite()
    {
        TestBackend backend("large-array");
        ScannerController controller(options());
        Replies replies(controller);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        const auto opened = replies.expect(controller.openDevice(u"test:0"_s));
        QVERIFY(opened.has_value());
        QCOMPARE(opened->error, Error::None);
        const auto descriptor = option(*opened, "int-constraint-array"_L1);
        QCOMPARE(descriptor.value("value"_L1).toArray().size(), 65536);

        QJsonArray words;
        for (int i = 0; i < 65536; ++i)
            words.append(i - 32768);
        const auto written = replies.expect(
            controller.setOption(reference(controller, *opened, "int-constraint-array"_L1), Action::Value, words));
        QVERIFY(written.has_value());
        QCOMPARE(written->error, Error::None);
        QCOMPARE(option(*written, "int-constraint-array"_L1).value("value"_L1).toArray(), words);
        controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Stopped, WaitMs);
    }

    void sparseDescriptorsAndCount()
    {
        TestBackend backend("sparse-options");
        ScannerController controller(options());
        Replies replies(controller);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        const auto opened = replies.expect(controller.openDevice(u"test:0"_s));
        QVERIFY(opened.has_value());
        QCOMPARE(opened->error, Error::None);
        const auto records = opened->data.value("options"_L1).toArray();
        QCOMPARE(records.at(0).toObject().value("value"_L1).toInt(), records.size());
        bool missing = false;
        for (const auto &record : records)
            missing |= record.toObject().value("available"_L1) == QJsonValue(false);
        QVERIFY(missing);
        QVERIFY(!option(*opened, "resolution"_L1).isEmpty());
        controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Stopped, WaitMs);
    }

    void closeReleasesLibraryOnDeviceThread()
    {
        TestBackend backend("slow-exit");
        auto config = options();
        config.shutdownTimeoutMs = 100;
        ScannerController controller(config);
        Replies replies(controller);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        const auto opened = replies.expect(controller.openDevice(u"test:0"_s));
        QVERIFY(opened && opened->connected);
        QElapsedTimer elapsed;
        elapsed.start();
        const auto closed = replies.expect(controller.closeDevice());
        QVERIFY(closed && closed->error == Error::None && !closed->connected);
        QVERIFY(elapsed.elapsed() >= 280);
        controller.stop();
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Stopped, WaitMs);
    }

    void discoveryShutdownSkipsBackendExitHooks()
    {
        TestBackend backend("late-exit-hook");
        ScannerController controller(options());
        Replies replies(controller);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        const auto devices = replies.expect(controller.discoverDevices());
        QVERIFY(devices && devices->error == Error::None);
        controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Stopped);
        QCOMPARE(controller.failure(), Failure::None);
    }

    void blockedDevice_data()
    {
        QTest::addColumn<QByteArray>("scenario");
        QTest::addColumn<DeviceState>("stalledState");
        QTest::addColumn<Failure>("failure");
        QTest::newRow("opening") << QByteArray("block-open") << DeviceState::Connecting
                                 << Failure::ConnectionTimeout;
        QTest::newRow("initializing") << QByteArray("block-options") << DeviceState::InitializingOptions
                                       << Failure::InitializationTimeout;
    }

    void blockedDevice()
    {
        QFETCH(QByteArray, scenario);
        QFETCH(DeviceState, stalledState);
        QFETCH(Failure, failure);
        TestBackend backend(scenario.constData());
        auto configure = options();
        configure.connectionTimeoutMs = 750;
        configure.initializationTimeoutMs = 750;
        ScannerController controller(configure);
        QSignalSpy pongs(&controller, &ScannerController::pingCompleted);
        Replies replies(controller);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        QVERIFY(controller.openDevice(u"test:0"_s));
        QTRY_COMPARE_WITH_TIMEOUT(controller.deviceState(), stalledState, WaitMs);
        QVERIFY(!controller.discoverDevices());
        QVERIFY(controller.ping());
        QTRY_COMPARE_WITH_TIMEOUT(pongs.size(), 1, 400);
        QCOMPARE(controller.deviceState(), stalledState);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.failure(), failure);
        QCOMPARE(controller.deviceState(), DeviceState::Disconnected);
        QVERIFY(replies.isEmpty());
    }
};

int main(int argc, char **argv)
{
    QCoreApplication application(argc, argv);
    if (argc == 2 && std::strcmp(argv[1], "--hardware") == 0)
        return hardwareCheck();
    qputenv("SANE_CONFIG_DIR", VIRTUAL_SANE_CONFIG);
    TestSaneSession test;
    return QTest::qExec(&test, argc, argv);
}

#include "test-sane-session.moc"
