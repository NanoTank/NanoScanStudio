// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannercontroller.h"

#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using NanoScanStudio::ScannerController;
using namespace NanoScanStudio::Control;
using namespace Qt::StringLiterals;

namespace {

using State = ScannerController::State;
using Failure = ScannerController::Failure;
constexpr int WaitMs = 3000;
const QString Session = u"0123456789abcdef0123456789abcdef"_s;

ScannerController::Options productionOptions()
{
    return {QStringLiteral(PRODUCTION_WORKER), {}};
}

ScannerController::Options peerOptions(const QString &scenario)
{
    return {QStringLiteral(TEST_PEER), {scenario}};
}

void startWorker(QProcess &process)
{
    process.start(QStringLiteral(PRODUCTION_WORKER), {"--parent-pid="_L1 + QString::number(::getpid())});
}

class Fifo
{
public:
    explicit Fifo(const QString &path, int mode)
        : m_path(path)
    {
        const auto name = QFile::encodeName(path);
        if (::mkfifo(name.constData(), S_IRUSR | S_IWUSR) == 0)
            fd = ::open(name.constData(), mode | O_NONBLOCK | O_CLOEXEC);
    }

    ~Fifo()
    {
        if (fd >= 0)
            ::close(fd);
    }

    const QString &path() const { return m_path; }
    int fd = -1;

private:
    const QString m_path;
};

class Subreaper
{
public:
    Subreaper()
    {
        active = ::prctl(PR_GET_CHILD_SUBREAPER, &m_previous, 0UL, 0UL, 0UL) == 0
            && ::prctl(PR_SET_CHILD_SUBREAPER, 1UL, 0UL, 0UL, 0UL) == 0;
    }

    ~Subreaper()
    {
        if (active)
            ::prctl(PR_SET_CHILD_SUBREAPER, static_cast<unsigned long>(m_previous), 0UL, 0UL, 0UL);
    }

    bool active = false;

private:
    int m_previous = 0;
};

class AdoptedWorker
{
public:
    ~AdoptedWorker()
    {
        if (pid > 1 && !reaped) {
            ::kill(pid, SIGKILL);
            for (int attempt = 0; attempt < 50 && !poll(); ++attempt)
                QThread::msleep(5);
        }
    }

    bool poll()
    {
        if (!reaped && pid > 1)
            reaped = ::waitpid(pid, &status, WNOHANG) == pid;
        return reaped;
    }

    pid_t pid = -1;
    int status = 0;
    bool reaped = false;
};

} // namespace

class TestScannerController : public QObject
{
    Q_OBJECT

private slots:
    void productionWorkerAndRestart()
    {
        ScannerController controller(productionOptions());
        QSignalSpy states(&controller, &ScannerController::stateChanged);
        QSignalSpy pongs(&controller, &ScannerController::pingCompleted);
        QCOMPARE(controller.state(), State::Idle);
        QVERIFY(!controller.ping());
        QVERIFY(controller.start());
        QVERIFY(!controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        QCOMPARE(states.size(), 3);
        QCOMPARE(states.at(0).at(0).value<State>(), State::Starting);
        QCOMPARE(states.at(1).at(0).value<State>(), State::Handshaking);
        QCOMPARE(states.at(2).at(0).value<State>(), State::Ready);
        QCOMPARE(controller.ping(), std::optional<quint32>(2));
        QCOMPARE(controller.ping(), std::optional<quint32>(3));
        controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Stopped);
        QCOMPARE(controller.failure(), Failure::None);
        QCOMPARE(pongs.size(), 2);
        QCOMPARE(pongs.at(0).at(0).toUInt(), 2U);
        QCOMPARE(pongs.at(1).at(0).toUInt(), 3U);
        QCOMPARE(states.at(3).at(0).value<State>(), State::Stopping);
        QCOMPARE(states.at(4).at(0).value<State>(), State::Stopped);

        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        QCOMPARE(controller.ping(), std::optional<quint32>(2));
        QTRY_COMPARE_WITH_TIMEOUT(pongs.size(), 3, WaitMs);
        controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Stopped);
    }

    void launchFailure_data()
    {
        QTest::addColumn<bool>("createFile");
        QTest::newRow("missing") << false;
        QTest::newRow("not-executable") << true;
    }

    void launchFailure()
    {
        QFETCH(bool, createFile);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(u"worker"_s);
        if (createFile) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("fixture"), 7);
            QVERIFY(file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        }
        ScannerController controller({path, {}});
        QVERIFY(controller.start());
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Failed);
        QCOMPARE(controller.failure(), Failure::StartFailed);
    }

    void handshakeTimeout()
    {
        auto options = peerOptions(u"stall-handshake"_s);
        options.handshakeTimeoutMs = 120;
        ScannerController controller(options);
        QSignalSpy states(&controller, &ScannerController::stateChanged);
        QVERIFY(controller.start());
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Failed);
        QCOMPARE(controller.failure(), Failure::HandshakeTimeout);
        QCOMPARE(states.size(), 3);
        QCOMPARE(states.at(1).at(0).value<State>(), State::Handshaking);
    }

    void stopDuringHandshake()
    {
        ScannerController controller(peerOptions(u"wait-for-eof"_s));
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Handshaking, WaitMs);
        controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Stopped);
        QCOMPARE(controller.failure(), Failure::None);
    }

    void fragmentedPeer()
    {
        ScannerController controller(peerOptions(u"fragmented"_s));
        QSignalSpy pongs(&controller, &ScannerController::pingCompleted);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        QVERIFY(controller.ping());
        QTRY_COMPARE_WITH_TIMEOUT(pongs.size(), 1, WaitMs);
        controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Stopped);
    }

    void normalExitWithoutShutdownReply()
    {
        ScannerController controller(peerOptions(u"shutdown-no-ack"_s));
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        controller.stop();
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Failed);
        QCOMPARE(controller.failure(), Failure::UnexpectedExit);
    }

    void failedPeer_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<Failure>("failure");
        QTest::addColumn<int>("pings");
        QTest::newRow("oversize") << u"oversized"_s << Failure::ProtocolViolation << 0;
        QTest::newRow("bad-json") << u"invalid-json"_s << Failure::ProtocolViolation << 0;
        QTest::newRow("version") << u"wrong-version"_s << Failure::UnsupportedVersion << 0;
        QTest::newRow("early-result") << u"early-pong"_s << Failure::ProtocolViolation << 0;
        QTest::newRow("closed-mid-frame") << u"closed-mid-frame"_s << Failure::ProtocolViolation << 0;
        QTest::newRow("closed-output-running") << u"closed-output-running"_s << Failure::FrameTimeout << 1;
        QTest::newRow("stale-session") << u"stale-session"_s << Failure::ProtocolViolation << 1;
        QTest::newRow("stale-request") << u"stale-request"_s << Failure::ProtocolViolation << 1;
        QTest::newRow("out-of-order") << u"out-of-order"_s << Failure::ProtocolViolation << 2;
        QTest::newRow("crashed") << u"crash"_s << Failure::UnexpectedExit << 1;
    }

    void failedPeer()
    {
        QFETCH(QString, scenario);
        QFETCH(Failure, failure);
        QFETCH(int, pings);
        auto options = peerOptions(scenario);
        options.frameTimeoutMs = 180;
        ScannerController controller(options);
        QSignalSpy pongs(&controller, &ScannerController::pingCompleted);
        QVERIFY(controller.start());
        if (pings) {
            QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
            for (int index = 0; index < pings; ++index)
                QVERIFY(controller.ping());
        }
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Failed);
        QCOMPARE(controller.failure(), failure);
        QCOMPARE(pongs.size(), 0);
    }

    void blockedWorker()
    {
        auto options = peerOptions(u"blocked"_s);
        options.shutdownTimeoutMs = 120;
        options.terminateGraceMs = 100;
        ScannerController controller(options);
        QVERIFY(controller.start());
        QTRY_COMPARE_WITH_TIMEOUT(controller.state(), State::Ready, WaitMs);
        for (qsizetype count = 0; count < ScannerController::MaxPendingPings; ++count)
            QVERIFY(controller.ping());
        QVERIFY(!controller.ping());

        QTimer ticker;
        int ticks = 0;
        connect(&ticker, &QTimer::timeout, &ticker, [&] { ++ticks; });
        ticker.start(5);
        QElapsedTimer elapsed;
        elapsed.start();
        controller.stop();
        QCOMPARE(controller.state(), State::Stopping);
        QTRY_VERIFY_WITH_TIMEOUT(controller.isSettled(), WaitMs);
        QCOMPARE(controller.state(), State::Failed);
        QCOMPARE(controller.failure(), Failure::ShutdownTimeout);
        QVERIFY(ticks >= 4);
        QVERIFY(elapsed.elapsed() >= 200);
    }

    void workerClosedInput_data()
    {
        QTest::addColumn<bool>("truncated");
        QTest::newRow("clean") << false;
        QTest::newRow("partial-input") << true;
    }

    void workerClosedInput()
    {
        QFETCH(bool, truncated);
        QProcess process;
        startWorker(process);
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::Running, WaitMs);
        auto hello = encode({Type::Hello, Session, 1});
        if (truncated)
            hello.chop(1);
        QCOMPARE(process.write(hello), hello.size());
        process.closeWriteChannel();
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, WaitMs);
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), int(truncated ? WorkerExit::ProtocolError : WorkerExit::Clean));
        QCOMPARE(process.readAllStandardOutput(), truncated ? QByteArray{} : encode({Type::Ready, Session, 1}));
    }

    void workerRejectsInvalidSequence_data()
    {
        QTest::addColumn<QString>("session");
        QTest::addColumn<quint32>("request");
        QTest::newRow("replay") << Session << 2U;
        QTest::newRow("wrong-session") << u"fedcba9876543210fedcba9876543210"_s << 3U;
        QTest::newRow("skipped-request") << Session << 4U;
    }

    void workerRejectsInvalidSequence()
    {
        QFETCH(QString, session);
        QFETCH(quint32, request);
        QProcess process;
        startWorker(process);
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::Running, WaitMs);
        const auto bytes = encode({Type::Hello, Session, 1}) + encode({Type::Ping, Session, 2})
            + encode({Type::Ping, session, request});
        QCOMPARE(process.write(bytes), bytes.size());
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, WaitMs);
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), int(WorkerExit::ProtocolError));
    }

    void workerBoundsOutputForBlockedReader()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        Fifo output(directory.filePath(u"unread-output"_s), O_RDONLY);
        QVERIFY(output.fd >= 0);
        const auto pipeCapacity = ::fcntl(output.fd, F_GETPIPE_SZ);
        QVERIFY(pipeCapacity > 0);
        QProcess process;
        process.setStandardOutputFile(output.path());
        startWorker(process);
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::Running, WaitMs);
        QByteArray batch = encode({Type::Hello, Session, 1});
        for (quint32 request = 2; batch.size() < pipeCapacity + MaxQueuedBytes + ReadChunkSize; ++request)
            batch.append(encode({Type::Ping, Session, request}));
        QCOMPARE(process.write(batch), batch.size());
        QTRY_COMPARE_WITH_TIMEOUT(process.state(), QProcess::NotRunning, WaitMs);
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QCOMPARE(process.exitCode(), int(WorkerExit::ResourceLimit));
    }

    void productionWorkerDiesWithParent()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        // Keep stdin open independently so EOF cannot explain the worker exit.
        Fifo input(directory.filePath(u"worker-input"_s), O_RDWR);
        QVERIFY(input.fd >= 0);
        Subreaper observer;
        QVERIFY(observer.active);
        AdoptedWorker worker;
        QProcess owner;
        owner.start(QStringLiteral(TEST_PEER),
                    {u"owner"_s, QStringLiteral(PRODUCTION_WORKER), input.path()});
        const auto hello = encode({Type::Hello, Session, 1});
        QCOMPARE(::write(input.fd, hello.constData(), hello.size()), hello.size());
        QTRY_VERIFY_WITH_TIMEOUT(owner.canReadLine(), WaitMs);
        worker.pid = owner.readLine().trimmed().toInt();
        QVERIFY(worker.pid > 1);
        owner.kill();
        QTRY_COMPARE_WITH_TIMEOUT(owner.state(), QProcess::NotRunning, WaitMs);
        QTRY_VERIFY_WITH_TIMEOUT(worker.poll(), WaitMs);
        QVERIFY(WIFSIGNALED(worker.status));
        QCOMPARE(WTERMSIG(worker.status), SIGKILL);
    }
};

QTEST_GUILESS_MAIN(TestScannerController)
#include "test-scanner-controller.moc"
