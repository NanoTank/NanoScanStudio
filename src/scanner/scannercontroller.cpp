// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannercontroller.h"

#include "parentdeath.h"

#include <QCoreApplication>
#include <QUuid>

#include <limits>
#include <utility>

namespace NanoScanStudio {

using namespace Qt::StringLiterals;

ScannerController::ScannerController(Options options, QObject *parent)
    : QObject(parent)
    , m_options(std::move(options))
    , m_process(new QProcess(this))
    , m_deadline(this)
    , m_frameDeadline(this)
{
    if (m_options.executable.isEmpty())
        m_options.executable = QCoreApplication::applicationDirPath() + "/nanoscanstudio-worker"_L1;

    m_process->setStandardErrorFile(QProcess::nullDevice());
    m_deadline.setSingleShot(true);
    m_deadline.setTimerType(Qt::PreciseTimer);
    m_frameDeadline.setSingleShot(true);
    m_frameDeadline.setTimerType(Qt::PreciseTimer);
    connect(&m_deadline, &QTimer::timeout, this, &ScannerController::deadlineExpired);
    connect(&m_frameDeadline, &QTimer::timeout, this, [this] { fail(Failure::FrameTimeout); });
    connect(m_process, &QProcess::started, this, &ScannerController::processStarted);
    connect(m_process, &QProcess::finished, this, &ScannerController::processFinished);
    connect(m_process, &QProcess::errorOccurred, this, &ScannerController::processError);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &ScannerController::readOutput);
}

ScannerController::~ScannerController()
{
    if (m_process->state() == QProcess::NotRunning)
        return;

    // QProcess destruction waits for a live child. Let the event loop reap it
    // if the owner is dropped before the normal asynchronous shutdown ends.
    disconnect(m_process, nullptr, this, nullptr);
    m_process->setParent(nullptr);
    connect(m_process, &QProcess::started, m_process, &QProcess::kill);
    connect(m_process, &QProcess::finished, m_process, &QObject::deleteLater);
    connect(m_process, &QProcess::errorOccurred, m_process, [process = m_process](auto error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    m_process->kill();
}

bool ScannerController::start()
{
    if (m_active)
        return false;

    m_active = true;
    m_session = QUuid::createUuid().toString(QUuid::Id128);
    const auto session = m_session;
    m_decoder = {};
    m_failure = Failure::None;
    m_lastRequest = 0;
    m_shutdownRequest = 0;
    m_readyReceived = false;
    m_shutdownReceived = false;
    const pid_t parent = ::getpid();
    auto arguments = m_options.arguments;
    arguments.append("--parent-pid="_L1 + QString::number(parent));
    m_process->setChildProcessModifier([parent] {
        if (!armParentDeath(parent))
            ::_exit(static_cast<int>(Control::WorkerExit::InvalidParent));
    });
    m_deadline.start(qMax(1, m_options.startTimeoutMs));
    setState(State::Starting);
    if (m_state == State::Starting && m_session == session)
        m_process->start(m_options.executable, arguments);
    return true;
}

void ScannerController::processStarted()
{
    if (m_state == State::Stopping) {
        m_process->closeWriteChannel();
        return;
    }
    if (m_state == State::Failed) {
        m_process->kill();
        return;
    }
    if (!send(Control::Type::Hello, ++m_lastRequest))
        return;
    m_deadline.start(qMax(1, m_options.handshakeTimeoutMs));
    setState(State::Handshaking);
}

std::optional<quint32> ScannerController::ping()
{
    if (m_state != State::Ready || m_process->state() != QProcess::Running
        || m_pings.size() >= MaxPendingPings
        || m_lastRequest >= std::numeric_limits<quint32>::max() - 1)
        return std::nullopt;
    const auto request = ++m_lastRequest;
    m_pings.enqueue(request);
    if (!send(Control::Type::Ping, request))
        return std::nullopt;
    return request;
}

void ScannerController::stop()
{
    if (m_finishing
        || (m_state != State::Ready && m_state != State::Handshaking && m_state != State::Starting))
        return;

    const auto previous = m_state;
    m_deadline.start(qMax(1, m_options.shutdownTimeoutMs));
    if (previous == State::Ready) {
        m_shutdownRequest = ++m_lastRequest;
        if (!send(Control::Type::Shutdown, m_shutdownRequest))
            return;
    } else if (previous == State::Handshaking) {
        m_process->closeWriteChannel();
    }
    setState(State::Stopping);
    if (m_process->state() == QProcess::NotRunning)
        finishRun();
}

bool ScannerController::send(Control::Type type, quint32 request)
{
    const auto frame = Control::encode({type, m_session, request});
    if (frame.isEmpty() || m_process->bytesToWrite() > Control::MaxQueuedBytes - frame.size()) {
        fail(Failure::ResourceLimit);
        return false;
    }
    if (m_process->write(frame) != frame.size()) {
        fail(Failure::TransportError);
        return false;
    }
    return true;
}

void ScannerController::readOutput()
{
    if (!m_active || m_state == State::Failed)
        return;
    if (m_process->bytesAvailable() > Control::MaxQueuedBytes) {
        fail(Failure::ResourceLimit);
        return;
    }
    while (m_process->bytesAvailable() > 0) {
        const auto bytes = m_process->read(Control::ReadChunkSize);
        if (bytes.isEmpty()) {
            fail(Failure::TransportError);
            return;
        }
        const auto error = m_decoder.feed(bytes, [this](const auto &message) {
            m_frameDeadline.stop();
            return receive(message);
        });
        if (error == Control::DecodeError::None && m_state != State::Failed) {
            if (m_decoder.hasPartialFrame() && !m_frameDeadline.isActive())
                m_frameDeadline.start(qMax(1, m_options.frameTimeoutMs));
            continue;
        }
        if (error != Control::DecodeError::None)
            fail(error == Control::DecodeError::UnsupportedVersion
                     ? Failure::UnsupportedVersion : Failure::ProtocolViolation);
        return;
    }
}

bool ScannerController::receive(const Control::Message &message)
{
    using Control::Type;
    if (message.session != m_session || m_shutdownReceived)
        return false;

    const bool waitingForReady = m_state == State::Handshaking
        || (m_state == State::Stopping && m_lastRequest == 1 && !m_readyReceived);
    if (waitingForReady) {
        if (message.type != Type::Ready || message.request != 1)
            return false;
        m_readyReceived = true;
        if (m_state == State::Handshaking) {
            m_deadline.stop();
            setState(State::Ready);
        }
        return true;
    }

    if (m_state != State::Ready && m_state != State::Stopping)
        return false;
    if (message.type == Type::Pong && !m_pings.isEmpty() && message.request == m_pings.head()) {
        m_pings.dequeue();
        emit pingCompleted(message.request);
        return true;
    }
    if (m_state == State::Stopping && m_pings.isEmpty() && message.type == Type::Stopped
        && message.request == m_shutdownRequest) {
        m_shutdownReceived = true;
        m_process->closeWriteChannel();
        return true;
    }
    return false;
}

void ScannerController::processError(QProcess::ProcessError error)
{
    if (!m_active)
        return;
    if (error == QProcess::FailedToStart) {
        fail(Failure::StartFailed);
        finishRun();
    } else if (error == QProcess::ReadError || error == QProcess::WriteError) {
        fail(Failure::TransportError);
    }
    // For CrashExit, inspect any remaining output when finished is delivered.
}

void ScannerController::processFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    if (!m_active)
        return;
    m_finishing = true;
    readOutput();
    if (m_state != State::Failed) {
        const bool normal = exitStatus == QProcess::NormalExit;
        if (m_decoder.hasPartialFrame()
            || (normal && exitCode == static_cast<int>(Control::WorkerExit::ProtocolError))) {
            fail(Failure::ProtocolViolation);
        } else if (normal && exitCode == static_cast<int>(Control::WorkerExit::UnsupportedVersion)) {
            fail(Failure::UnsupportedVersion);
        } else if (normal && exitCode == static_cast<int>(Control::WorkerExit::TransportError)) {
            fail(Failure::TransportError);
        } else if (normal && exitCode == static_cast<int>(Control::WorkerExit::ResourceLimit)) {
            fail(Failure::ResourceLimit);
        } else if (m_state != State::Stopping || !normal || exitCode != 0
                   || (m_shutdownRequest != 0 && !m_shutdownReceived)) {
            fail(Failure::UnexpectedExit);
        }
    }
    finishRun();
}

void ScannerController::deadlineExpired()
{
    switch (m_state) {
    case State::Starting:
        fail(Failure::StartTimeout);
        break;
    case State::Handshaking:
        fail(Failure::HandshakeTimeout);
        break;
    case State::Stopping:
        fail(Failure::ShutdownTimeout);
        break;
    case State::Failed:
        m_process->kill();
        break;
    default:
        break;
    }
}

void ScannerController::fail(Failure failure)
{
    if (m_state == State::Failed)
        return;
    m_failure = failure;
    m_deadline.stop();
    m_frameDeadline.stop();
    m_process->closeReadChannel(QProcess::StandardOutput);
    if (failure == Failure::ShutdownTimeout) {
        m_process->terminate();
        m_deadline.start(qMax(1, m_options.terminateGraceMs));
    } else {
        m_process->kill();
    }
    setState(State::Failed);
}

void ScannerController::finishRun()
{
    m_deadline.stop();
    m_frameDeadline.stop();
    m_pings.clear();
    if (m_state != State::Failed)
        setState(State::Stopped);
    m_finishing = false;
    m_active = false;
    emit settled();
}

void ScannerController::setState(State state)
{
    m_state = state;
    emit stateChanged(state);
}

} // namespace NanoScanStudio
