// SPDX-License-Identifier: GPL-3.0-or-later
#include "probe.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <iostream>
#include <memory>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace NanoScanStudio {
namespace {

constexpr auto ProbeExpiry = 3000;
constexpr auto IdleExpiry = 350;
constexpr auto CancelGrace = 120;
constexpr auto TerminateGrace = 80;

enum class State { Launching, Initializing, Scanning, Cancelling, Error, Finished };
enum class Outcome { Complete, Cancelled, Killed, Crash, Error };

struct Result {
    Outcome outcome = Outcome::Error;
    qint64 received = 0;
    qint64 elapsedMs = 0;
    qint64 readyMs = -1;
    qint64 cancelMs = -1;
    qint64 workerKiB = -1;
    qint64 maxTickGapMs = 0;
    int ticks = 0;
    bool creditPaused = false;
    bool abnormalExit = false;
    const char* cause = "";
};

const char* modeName(Mode mode)
{
    switch (mode) {
    case Mode::Pipe: return "pipe";
    case Mode::Socket: return "socket";
    case Mode::File: return "file";
    case Mode::FileShort: return "file-short";
    case Mode::Cancel: return "cancel";
    case Mode::Block:
    case Mode::OwnerExit: return "block";
    case Mode::Crash: return "crash";
    }
    return "";
}

const char* outcomeName(Outcome outcome)
{
    switch (outcome) {
    case Outcome::Complete: return "complete";
    case Outcome::Cancelled: return "cancelled";
    case Outcome::Killed: return "killed";
    case Outcome::Crash: return "crash";
    case Outcome::Error: return "error";
    }
    return "";
}

class Probe : public QObject {
public:
    Probe(QString program, Mode mode, qint64 bytes, bool pauseCredit = false)
        : m_program(std::move(program)), m_mode(mode), m_size(bytes), m_pauseCredit(pauseCredit)
    {
        m_deadline.setSingleShot(true);
        m_deadline.setTimerType(Qt::PreciseTimer);
        connect(&m_deadline, &QTimer::timeout, this, &Probe::expired);
        m_heartbeat.setInterval(10);
        m_heartbeat.setTimerType(Qt::PreciseTimer);
        connect(&m_heartbeat, &QTimer::timeout, this, [this] {
            const auto now = m_clock.elapsed();
            m_result.maxTickGapMs = std::max(m_result.maxTickGapMs, now - m_lastTick);
            m_lastTick = now;
            ++m_result.ticks;
        });
        m_process.setStandardErrorFile(QProcess::nullDevice());
        connect(&m_process, &QProcess::started, this, [this] {
            m_state = State::Initializing;
            m_deadline.start(ProbeExpiry);
        });
        connect(&m_process, &QProcess::readyReadStandardOutput, this, &Probe::readOutput);
        connect(&m_process, &QProcess::finished, this, &Probe::finished);
        connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                fail("start-failed");
            } else if (error == QProcess::ReadError || error == QProcess::WriteError) {
                fail("pipe-error");
            }
        });
    }

    Result execute()
    {
        if (m_mode == Mode::Socket || fileMode()) {
            m_scratch = std::make_unique<QTemporaryDir>(QDir::tempPath() + "/nanoscan-ipc.XXXXXXXX");
            if (!m_scratch->isValid()) {
                m_result.cause = "scratch-failed";
                return m_result;
            }
            m_endpoint = m_scratch->filePath(m_mode == Mode::Socket ? "pipe" : "samples.raw");
        }
        if (m_mode == Mode::Socket && !listen()) {
            m_result.cause = "listen-failed";
            return m_result;
        }
        m_clock.start();
        m_heartbeat.start();
        m_deadline.start(ProbeExpiry);
        m_process.start(m_program, {QString::fromLatin1(modeName(m_mode)), QString::number(m_size),
                                   m_endpoint, QString::number(QCoreApplication::applicationPid())});
        if (m_state != State::Error) {
            m_loop.exec();
        }
        m_heartbeat.stop();
        // Console-only verification after the asynchronous worker session.
        // Real disk validation must run off the UI thread.
        if (m_result.outcome == Outcome::Complete && fileMode() && !verifyFile()) {
            m_result.outcome = Outcome::Error;
            m_result.cause = "invalid-file";
        }
        m_result.elapsedMs = m_clock.elapsed();
        return m_result;
    }

private:
    bool fileMode() const { return m_mode == Mode::File || m_mode == Mode::FileShort; }

    bool listen()
    {
        m_server.setSocketOptions(QLocalServer::UserAccessOption);
        connect(&m_server, &QLocalServer::newConnection, this, [this] {
            auto* incoming = m_server.nextPendingConnection();
            if (!incoming) {
                fail("missing-peer");
                return;
            }
            m_socket = incoming;
            incoming->setReadBufferSize(BlockBytes);
            m_server.close();
            connect(incoming, &QLocalSocket::readyRead, this, [this] { consume(*m_socket); });
            connect(incoming, &QLocalSocket::disconnected, this, [this] {
                consume(*m_socket);
                if (m_result.received != m_size && m_state == State::Scanning) {
                    fail("short-socket");
                }
            });
            consume(*incoming);
        });
        return m_server.listen(m_endpoint);
    }

    void fail(const char* cause)
    {
        if (m_state == State::Error || m_state == State::Finished) {
            return;
        }
        m_state = State::Error;
        m_result.cause = cause;
        m_deadline.stop();
        if (m_process.state() == QProcess::NotRunning) {
            m_loop.quit();
        } else {
            m_process.kill();
        }
    }

    void send(const QByteArray& command)
    {
        if (m_process.write(command) != command.size()) {
            fail("command-write");
        }
    }

    void cancel(bool timedOut)
    {
        m_state = State::Cancelling;
        m_cancelRequested = m_clock.elapsed();
        m_timedOut = timedOut;
        send("CANCEL\n");
        if (m_state == State::Cancelling) {
            m_deadline.start(CancelGrace);
        }
    }

    void expired()
    {
        switch (m_state) {
        case State::Launching: fail("launch-timeout"); break;
        case State::Initializing: fail("ready-timeout"); break;
        case State::Scanning: cancel(true); break;
        case State::Cancelling:
            if (!m_terminateSent) {
                m_terminateSent = true;
                m_process.terminate();
                m_deadline.start(TerminateGrace);
            } else {
                m_killSent = true;
                m_process.kill();
            }
            break;
        case State::Error:
        case State::Finished:
            break;
        }
    }

    void refreshIdle()
    {
        m_deadline.start(m_mode == Mode::Block || m_mode == Mode::OwnerExit ? IdleExpiry : ProbeExpiry);
    }

    void readOutput()
    {
        if ((m_mode == Mode::Pipe || m_mode == Mode::Crash) && m_state == State::Scanning
            && m_result.received < m_size) {
            consume(m_process);
            if (m_result.received < m_size || m_state == State::Error) {
                return;
            }
        }
        while (m_state != State::Error && m_process.canReadLine()) {
            std::array<char, LineLimit + 1> buffer{};
            const auto length = m_process.readLine(buffer.data(), buffer.size());
            if (length <= 0 || buffer[length - 1] != '\n') {
                fail("line-too-long");
                return;
            }
            const QByteArrayView line(buffer.data(), length - 1);
            handleLine(line);
            // Bytes following READY are only possible after GO.
        }
        if (m_process.bytesAvailable() >= LineLimit) {
            fail("line-too-long");
        }
    }

    void handleLine(QByteArrayView line)
    {
        if (m_state == State::Initializing && line == "READY 1") {
            m_result.readyMs = m_clock.elapsed();
            m_state = State::Scanning;
            send("GO\n");
            if (m_state == State::Scanning) {
                refreshIdle();
            }
        } else if (m_state == State::Scanning && line == "WAIT" && m_mode == Mode::Cancel) {
            cancel(false);
        } else if (m_state == State::Scanning && line == "BLOCKED"
                   && (m_mode == Mode::Block || m_mode == Mode::OwnerExit)) {
            if (m_mode == Mode::OwnerExit) {
                std::cout << m_process.processId() << std::endl;
                _exit(0);
            }
            m_blockConfirmed = true;
        } else if (m_state == State::Cancelling && line == "CANCELLED" && !m_cancelAck) {
            m_cancelAck = true;
        } else if (m_state == State::Scanning && !m_done && fileMode() && line.startsWith("BYTES ")) {
            bool valid = false;
            const auto bytes = line.sliced(6).toLongLong(&valid);
            if (!valid || bytes <= m_fileProgress || bytes > m_size || bytes % BlockBytes != 0) {
                fail("invalid-progress");
                return;
            }
            m_fileProgress = bytes;
            refreshIdle();
        } else if (m_state == State::Scanning && !m_done && line.startsWith("DONE ")) {
            bool valid = false;
            m_result.workerKiB = line.sliced(5).toLongLong(&valid);
            if (!valid || m_result.workerKiB <= 0 || (!fileMode() && m_result.received != m_size)) {
                fail("invalid-completion");
                return;
            }
            m_done = true;
        } else {
            fail("unexpected-control");
        }
    }

    void consume(QIODevice& device)
    {
        if (m_state != State::Scanning) {
            return;
        }
        if (m_waitingCredit && device.bytesAvailable() > 0) {
            fail("credit-exceeded");
            return;
        }
        while (m_result.received < m_size && device.bytesAvailable() > 0) {
            const auto count = device.read(m_buffer.data() + m_used, BlockBytes - m_used);
            if (count <= 0) {
                fail("read-data");
                return;
            }
            m_used += count;
            m_result.received += count;
            refreshIdle();
            if (m_used == BlockBytes) {
                if (!checkBlock(m_result.received - BlockBytes)) {
                    fail("sample-mismatch");
                    return;
                }
                m_used = 0;
                if (m_pauseCredit && m_result.received == BlockBytes) {
                    m_waitingCredit = true;
                    QTimer::singleShot(75, this, [this] {
                        if (m_state == State::Scanning) {
                            m_waitingCredit = false;
                            m_result.creditPaused = true;
                            send("NEXT\n");
                        }
                    });
                    return;
                }
                send("NEXT\n");
                if (m_state == State::Error) {
                    return;
                }
            }
        }
        if (&device == m_socket && device.bytesAvailable() > 0) {
            fail("excess-socket-data");
        }
    }

    bool checkBlock(qint64 offset)
    {
        stamp(m_expected, offset);
        return std::memcmp(m_expected.data(), m_buffer.data(), BlockBytes) == 0;
    }

    bool verifyFile()
    {
        QFile file(m_endpoint);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Unbuffered) || file.size() != m_size) {
            return false;
        }
        while (m_result.received < m_size) {
            qint64 offset = 0;
            while (offset < BlockBytes) {
                const auto count = file.read(m_buffer.data() + offset, BlockBytes - offset);
                if (count <= 0) {
                    return false;
                }
                offset += count;
            }
            if (!checkBlock(m_result.received)) {
                return false;
            }
            m_result.received += BlockBytes;
        }
        return file.atEnd();
    }

    void finished(int exitCode, QProcess::ExitStatus exitStatus)
    {
        readOutput();
        m_deadline.stop();
        m_result.abnormalExit = exitStatus == QProcess::CrashExit;
        const bool normal = !m_result.abnormalExit && exitCode == 0;
        if (m_state == State::Cancelling) {
            m_result.cancelMs = m_clock.elapsed() - m_cancelRequested;
            if (m_cancelAck && normal) {
                m_result.outcome = Outcome::Cancelled;
                m_result.cause = m_timedOut ? "idle-timeout" : "user";
            } else if (m_killSent && m_result.abnormalExit && m_blockConfirmed) {
                m_result.outcome = Outcome::Killed;
                m_result.cause = "idle-timeout";
            } else {
                m_result.cause = "unconfirmed-cancellation";
            }
        } else if (m_state != State::Error && m_result.abnormalExit) {
            m_result.outcome = Outcome::Crash;
            m_result.cause = "unexpected-exit";
        } else if (m_state == State::Scanning && m_done && normal
                   && m_process.bytesAvailable() == 0) {
            m_result.outcome = Outcome::Complete;
        } else if (m_state != State::Error) {
            m_result.cause = "missing-completion";
        }
        m_state = State::Finished;
        m_loop.quit();
    }

    QString m_program;
    Mode m_mode;
    qint64 m_size;
    bool m_pauseCredit;
    std::unique_ptr<QTemporaryDir> m_scratch;
    QString m_endpoint;
    QProcess m_process;
    QLocalServer m_server;
    QLocalSocket* m_socket = nullptr;
    QEventLoop m_loop;
    QTimer m_deadline;
    QTimer m_heartbeat;
    QElapsedTimer m_clock;
    State m_state = State::Launching;
    Result m_result;
    Block m_expected = makeBlock();
    Block m_buffer{};
    qint64 m_used = 0;
    qint64 m_lastTick = 0;
    qint64 m_fileProgress = 0;
    qint64 m_cancelRequested = 0;
    bool m_done = false;
    bool m_cancelAck = false;
    bool m_timedOut = false;
    bool m_terminateSent = false;
    bool m_killSent = false;
    bool m_blockConfirmed = false;
    bool m_waitingCredit = false;
};

void report(const char* name, const Result& result)
{
    std::cout << name << " outcome=" << outcomeName(result.outcome)
              << " elapsed_ms=" << result.elapsedMs << " ready_ms=" << result.readyMs
              << " bytes=" << result.received << " host_peak_kib=" << peakKiB()
              << " worker_peak_kib=" << result.workerKiB
              << " ticks=" << result.ticks << " max_tick_gap_ms=" << result.maxTickGapMs
              << " cancel_ms=" << result.cancelMs << " credit_paused=" << result.creditPaused
              << " abnormal_exit=" << result.abnormalExit << " cause=" << result.cause << '\n';
}

// An outer test observer adopts and reaps the synthetic grandchild. Its
// waits are outside the controller's responsiveness measurement.
bool checkParentLoss(const QString& worker)
{
    if (prctl(PR_SET_CHILD_SUBREAPER, 1) != 0) {
        return false;
    }
    QProcess owner;
    owner.setStandardErrorFile(QProcess::nullDevice());
    owner.start(QCoreApplication::applicationFilePath(), {worker, "owner-exit"});
    if (!owner.waitForFinished(5000) || owner.exitStatus() != QProcess::NormalExit || owner.exitCode() != 0) {
        return false;
    }
    bool valid = false;
    const auto pid = owner.readAllStandardOutput().trimmed().toInt(&valid);
    if (!valid || pid <= 1) {
        return false;
    }
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    int status = 0;
    while (std::chrono::steady_clock::now() < end) {
        const auto result = waitpid(pid, &status, WNOHANG);
        if (result != 0) {
            return result == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    // The observer owns this child and must reap it even if the check fails.
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    return false;
}

bool lifecycle(const QString& worker)
{
    const auto cancelled = Probe(worker, Mode::Cancel, 0).execute();
    report("cooperative", cancelled);
    const auto killed = Probe(worker, Mode::Block, 0).execute();
    report("blocked", killed);
    const auto recovered = Probe(worker, Mode::Pipe, MiB, true).execute();
    report("restart_after_timeout", recovered);
    const auto crashed = Probe(worker, Mode::Crash, MiB).execute();
    report("partial_pipe", crashed);
    const auto restart = Probe(worker, Mode::Pipe, MiB).execute();
    report("restart_after_crash", restart);
    const auto shortFile = Probe(worker, Mode::FileShort, MiB).execute();
    report("partial_file", shortFile);
    const bool reaped = checkParentLoss(worker);
    std::cout << "parent_loss_worker_reaped=" << reaped << '\n';
    return cancelled.outcome == Outcome::Cancelled && cancelled.received == 0
        && killed.outcome == Outcome::Killed && killed.ticks >= 15 && killed.maxTickGapMs < IdleExpiry
        && recovered.outcome == Outcome::Complete && recovered.creditPaused
        && crashed.outcome == Outcome::Crash && crashed.received == BlockBytes + BlockBytes / 2
        && restart.outcome == Outcome::Complete && restart.received == MiB
        && shortFile.outcome == Outcome::Error && QByteArrayView(shortFile.cause) == "invalid-file"
        && reaped;
}

} // namespace
} // namespace NanoScanStudio

int main(int argc, char** argv)
{
    using namespace NanoScanStudio;
    std::cout << std::unitbuf;
    QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.size() == 3 && arguments.at(2) == QStringLiteral("lifecycle")) {
        return lifecycle(arguments.at(1)) ? 0 : 1;
    }
    if (arguments.size() == 3 && arguments.at(2) == QStringLiteral("owner-exit")) {
        Probe(arguments.at(1), Mode::OwnerExit, 0).execute();
        return 1;
    }
    if (arguments.size() == 4) {
        const auto transport = arguments.at(2);
        bool valid = false;
        const auto mb = arguments.at(3).toInt(&valid);
        if (valid && (mb == 64 || mb == 256)) {
            Mode mode;
            if (transport == QStringLiteral("pipe")) {
                mode = Mode::Pipe;
            } else if (transport == QStringLiteral("socket")) {
                mode = Mode::Socket;
            } else if (transport == QStringLiteral("file")) {
                mode = Mode::File;
            } else {
                return 2;
            }
            const auto result = Probe(arguments.at(1), mode, mb * MiB).execute();
            report(modeName(mode), result);
            return result.outcome == Outcome::Complete ? 0 : 1;
        }
    }
    std::cerr << "usage: probe-controller WORKER lifecycle | WORKER pipe|socket|file 64|256\n";
    return 2;
}
