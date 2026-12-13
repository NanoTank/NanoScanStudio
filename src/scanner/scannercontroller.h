// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "controlprotocol.h"

#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QStringList>
#include <QTimer>

#include <optional>

namespace NanoScanStudio {

class ScannerController final : public QObject
{
    Q_OBJECT

public:
    struct Options
    {
        QString executable;
        QStringList arguments;
        int startTimeoutMs = 5000;
        int handshakeTimeoutMs = 3000;
        int shutdownTimeoutMs = 2000;
        int terminateGraceMs = 500;
        int frameTimeoutMs = 2000;
    };

    enum class State { Idle, Starting, Handshaking, Ready, Stopping, Stopped, Failed };
    Q_ENUM(State)
    enum class Failure {
        None,
        StartFailed,
        StartTimeout,
        HandshakeTimeout,
        FrameTimeout,
        ShutdownTimeout,
        TransportError,
        ProtocolViolation,
        UnsupportedVersion,
        ResourceLimit,
        UnexpectedExit,
    };
    Q_ENUM(Failure)

    static constexpr qsizetype MaxPendingPings = 8;

    explicit ScannerController(Options options, QObject *parent = nullptr);
    ~ScannerController() override;

    State state() const { return m_state; }
    Failure failure() const { return m_failure; }
    bool isSettled() const { return !m_active; }

    bool start();
    void stop();
    std::optional<quint32> ping();

signals:
    void stateChanged(State state);
    void pingCompleted(quint32 request);
    void settled();

private:
    void processStarted();
    void processError(QProcess::ProcessError error);
    void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void readOutput();
    void deadlineExpired();
    bool receive(const Control::Message &message);
    bool send(Control::Type type, quint32 request);
    void setState(State state);
    void fail(Failure failure);
    void finishRun();

    Options m_options;
    QProcess *m_process;
    QTimer m_deadline;
    QTimer m_frameDeadline;
    Control::Decoder m_decoder;
    QQueue<quint32> m_pings;
    QString m_session;
    quint32 m_lastRequest = 0;
    quint32 m_shutdownRequest = 0;
    State m_state = State::Idle;
    Failure m_failure = Failure::None;
    bool m_active = false;
    bool m_finishing = false;
    bool m_readyReceived = false;
    bool m_shutdownReceived = false;
};

} // namespace NanoScanStudio
