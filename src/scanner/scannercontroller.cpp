// SPDX-License-Identifier: GPL-3.0-or-later
#include "scannercontroller.h"

#include "parentdeath.h"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QPromise>
#include <QThreadPool>
#include <QUuid>

#include <limits>
#include <type_traits>
#include <utility>

namespace NanoScanStudio {

using namespace Qt::StringLiterals;

namespace {

template <typename Work, typename Done>
void runIo(QObject *owner, Work work, Done done)
{
    using Result = std::invoke_result_t<Work>;
    auto promise = std::make_shared<QPromise<Result>>();
    auto *watcher = new QFutureWatcher<Result>(owner);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, owner, [watcher, done = std::move(done)] {
        watcher->deleteLater();
        done(watcher->result());
    });
    promise->start();
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, work = std::move(work)] {
        promise->addResult(work());
        promise->finish();
    });
}

} // namespace

ScannerController::ScannerController(Options options, QObject *parent)
    : QObject(parent)
    , m_options(std::move(options))
    , m_process(new QProcess(this))
    , m_deadline(this)
    , m_frameDeadline(this)
    , m_deviceDeadline(this)
    , m_captureDeadline(this)
{
    if (m_options.executable.isEmpty())
        m_options.executable = QCoreApplication::applicationDirPath() + "/nanoscanstudio-worker"_L1;

    m_process->setStandardErrorFile(QProcess::nullDevice());
    m_deadline.setSingleShot(true);
    m_deadline.setTimerType(Qt::PreciseTimer);
    m_frameDeadline.setSingleShot(true);
    m_frameDeadline.setTimerType(Qt::PreciseTimer);
    m_deviceDeadline.setSingleShot(true);
    m_deviceDeadline.setTimerType(Qt::PreciseTimer);
    m_captureDeadline.setSingleShot(true);
    m_captureDeadline.setTimerType(Qt::PreciseTimer);
    connect(&m_deadline, &QTimer::timeout, this, &ScannerController::deadlineExpired);
    connect(&m_frameDeadline, &QTimer::timeout, this, [this] { fail(Failure::FrameTimeout); });
    connect(&m_deviceDeadline, &QTimer::timeout, this, &ScannerController::deviceDeadlineExpired);
    connect(&m_captureDeadline, &QTimer::timeout, this, &ScannerController::captureDeadlineExpired);
    connect(m_process, &QProcess::started, this, &ScannerController::processStarted);
    connect(m_process, &QProcess::finished, this, &ScannerController::processFinished);
    connect(m_process, &QProcess::errorOccurred, this, &ScannerController::processError);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &ScannerController::readOutput);
    connect(m_process, &QProcess::bytesWritten, this, &ScannerController::pumpUpload);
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
    connect(m_process, &QProcess::finished, m_process,
            [process = m_process, job = m_capture ? m_capture->job : nullptr] {
                // Keep the worker's job alive until it has actually exited.
                process->deleteLater();
            });
    connect(m_process, &QProcess::errorOccurred, m_process, [process = m_process](auto error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    m_process->kill();
}

bool ScannerController::start()
{
    if (m_active || m_recovery == Recovery::WaitingForExit)
        return false;

    m_active = true;
    m_session = QUuid::createUuid().toString(QUuid::Id128);
    const auto session = m_session;
    m_decoder = {};
    m_failure = Failure::None;
    m_lastRequest = 0;
    m_shutdownRequest = 0;
    m_latestGeneration = 0;
    m_readyReceived = false;
    m_shutdownReceived = false;
    m_killSent = false;
    m_exitUnconfirmed = false;
    startJobStore();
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
        forceWorkerExit();
        return;
    }
    if (!send(Control::Type::Hello, ++m_lastRequest))
        return;
    m_deadline.start(qMax(1, m_options.handshakeTimeoutMs));
    setState(State::Handshaking);
}

std::optional<quint32> ScannerController::ping()
{
    const quint32 reserved = captureState() == CaptureState::Acquiring ? 2 : 1;
    if (m_state != State::Ready || m_process->state() != QProcess::Running
        || m_pings.size() >= MaxPendingPings
        || m_lastRequest >= std::numeric_limits<quint32>::max() - reserved)
        return std::nullopt;
    const auto request = ++m_lastRequest;
    m_pings.enqueue(request);
    if (!send(Control::Type::Ping, request))
        return std::nullopt;
    return request;
}

void ScannerController::stop()
{
    m_recovery = Recovery::None;
    beginShutdown();
}

void ScannerController::beginShutdown()
{
    if (m_finishing
        || (m_state != State::Ready && m_state != State::Handshaking && m_state != State::Starting))
        return;

    const auto previous = m_state;
    m_deviceDeadline.stop();
    m_captureDeadline.stop();
    if (m_device)
        m_device->upload.clear();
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

bool ScannerController::reconnect()
{
    if (m_knownDevice.isEmpty() || m_recovery != Recovery::None
        || (m_active && m_state != State::Failed && m_state != State::Stopping
            && (m_state != State::Ready || m_device || m_capture)))
        return false;
    m_recovery = Recovery::WaitingForExit;
    if (!m_active)
        startRecovery();
    else if (m_state == State::Ready)
        beginShutdown();
    return true;
}

void ScannerController::startRecovery()
{
    if (m_recovery == Recovery::WaitingForExit && !m_active) {
        m_recovery = Recovery::Starting;
        start();
    }
}

bool ScannerController::send(Control::Type type, quint32 request, const QJsonObject &data)
{
    const auto frame = Control::encode({type, m_session, request, data});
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

std::optional<quint32> ScannerController::discoverDevices()
{
    return beginDevice(Control::Type::Discover);
}

std::optional<quint32> ScannerController::openDevice(const QString &id)
{
    if (m_deviceState != DeviceState::Disconnected || !Device::validDeviceId(id))
        return std::nullopt;
    return beginDevice(Control::Type::OpenDevice, {{"id"_L1, id}});
}

std::optional<quint32> ScannerController::closeDevice()
{
    if (m_deviceState != DeviceState::Connected)
        return std::nullopt;
    return beginDevice(Control::Type::CloseDevice);
}

std::optional<quint32> ScannerController::listOptions()
{
    if (m_deviceState != DeviceState::Connected)
        return std::nullopt;
    return beginDevice(Control::Type::ListOptions);
}

std::optional<quint32> ScannerController::setOption(const Device::OptionReference &option,
                                                    Device::Action action, const QJsonValue &value)
{
    if (m_state != State::Ready || m_device || m_deviceState != DeviceState::Connected
        || option.session != m_session || option.generation <= 0 || option.index < 0
        || (action == Device::Action::Value && !Device::validUploadValue(value)))
        return std::nullopt;
    QByteArray upload;
    if (action == Device::Action::Value) {
        upload = QJsonDocument(QJsonObject{{"value"_L1, value}}).toJson(QJsonDocument::Compact);
        if (upload.size() > Device::MaxTransferBytes)
            return std::nullopt;
    }
    return beginDevice(Control::Type::SetOption, Device::encodeChange(option, action), std::move(upload));
}

std::optional<quint32> ScannerController::beginDevice(Control::Type type, const QJsonObject &data,
                                                       QByteArray upload)
{
    using Control::Type;
    if (m_state != State::Ready || m_process->state() != QProcess::Running || m_device || m_capture
        || m_recovery != Recovery::None
        || m_lastRequest >= std::numeric_limits<quint32>::max() - 1)
        return std::nullopt;
    const auto request = ++m_lastRequest;
    m_device = DeviceRequest{type, request, std::move(upload), 0, {}, false,
                             m_deviceState == DeviceState::Connected};
    if (type == Type::OpenDevice)
        m_knownDevice = data.value("id"_L1).toString();
    if (!send(type, request, data))
        return std::nullopt;
    const bool connecting = type == Type::OpenDevice || type == Type::Discover;
    m_deviceDeadline.start(qMax(1, connecting ? m_options.connectionTimeoutMs
                                             : m_options.initializationTimeoutMs));
    if (type == Type::OpenDevice)
        setDeviceState(DeviceState::Connecting);
    else if (type == Type::CloseDevice)
        setDeviceState(DeviceState::Closing);
    pumpUpload();
    return request;
}

ScannerController::CaptureState ScannerController::captureState() const
{
    return m_capture ? m_capture->phase : CaptureState::Idle;
}

std::optional<quint64> ScannerController::capture()
{
    if (m_state != State::Ready || m_process->state() != QProcess::Running
        || m_deviceState != DeviceState::Connected || m_device || m_capture
        || m_lastCapture == std::numeric_limits<quint64>::max()
        || m_lastRequest >= std::numeric_limits<quint32>::max() - 2)
        return std::nullopt;
    const auto request = ++m_lastCapture;
    m_capture.emplace();
    m_capture->request = request;
    m_captureDeadline.start(qMax(1, m_options.preparationTimeoutMs));
    if (m_jobStore)
        prepareCapture();
    else
        startJobStore();
    emit captureStateChanged(CaptureState::Preparing);
    return request;
}

bool ScannerController::cancelCapture()
{
    if (captureState() == CaptureState::Cancelling)
        return true;
    if (!m_capture || m_state != State::Ready || m_finishing)
        return false;
    beginCaptureCancellation(Capture::Error::Cancelled);
    return true;
}

void ScannerController::beginCaptureCancellation(Capture::Error reason)
{
    const auto phase = captureState();
    if (phase == CaptureState::Preparing || phase == CaptureState::Validating) {
        const auto stage = phase == CaptureState::Preparing ? Capture::Stage::Prepare : Capture::Stage::Validate;
        finishCapture({{reason, stage, {}}, {}});
        return;
    }
    m_capture->phase = CaptureState::Cancelling;
    m_capture->cancellation = Capture::Problem{reason, Capture::Stage::Read, {}};
    m_capture->cancelRequest = ++m_lastRequest;
    if (!send(Control::Type::CancelCapture, m_capture->cancelRequest,
              {{"capture-request"_L1, qint64(m_capture->wireRequest)}}))
        return;
    m_captureDeadline.start(qMax(1, m_options.cancellationGraceMs));
    emit captureStateChanged(CaptureState::Cancelling);
}

void ScannerController::captureDeadlineExpired()
{
    if (captureState() == CaptureState::Cancelling) {
        fail(m_capture->cancellation->error == Capture::Error::Timeout ? Failure::CaptureTimeout
                                                                      : Failure::CancellationTimeout, true);
    } else if (m_capture) {
        beginCaptureCancellation(Capture::Error::Timeout);
    }
}

void ScannerController::startJobStore()
{
    if (m_jobStore || m_jobStoreStarting)
        return;
    m_jobStoreStarting = true;
    runIo(this, [] {
        Capture::Problem problem;
        auto store = Capture::JobStore::create(problem);
        return std::pair{std::move(store), problem};
    }, [this](const auto &result) {
        m_jobStoreStarting = false;
        m_jobStore = result.first;
        if (m_state != State::Ready || captureState() != CaptureState::Preparing)
            return;
        if (m_jobStore)
            prepareCapture();
        else
            finishCapture({result.second, {}});
    });
}

void ScannerController::prepareCapture()
{
    runIo(this, [store = m_jobStore] {
        Capture::Problem problem;
        auto job = store->createJob(problem);
        return std::pair{std::move(job), problem};
    }, [this, request = m_capture->request, session = m_session](const auto &result) {
        if (m_state != State::Ready || captureState() != CaptureState::Preparing
            || m_session != session || m_capture->request != request)
            return;
        if (!result.first) {
            finishCapture({result.second, {}});
            return;
        }
        if (m_lastRequest >= std::numeric_limits<quint32>::max() - 2) {
            finishCapture({{Capture::Error::ResourceLimit, Capture::Stage::Prepare, {}}, {}});
            return;
        }
        const auto wireRequest = ++m_lastRequest;
        m_capture->job = result.first;
        m_capture->wireRequest = wireRequest;
        m_capture->phase = CaptureState::Acquiring;
        if (send(Control::Type::Capture, wireRequest, Capture::encodeTarget(m_capture->job->target()))) {
            m_captureDeadline.start(qMax(1, m_options.captureTimeoutMs));
            emit captureStateChanged(CaptureState::Acquiring);
        }
    });
}

bool ScannerController::receiveCapture(const Control::Message &message)
{
    using Control::Type;
    if ((captureState() != CaptureState::Acquiring && captureState() != CaptureState::Cancelling)
        || message.request != m_capture->wireRequest || m_capture->wireComplete)
        return false;
    const bool publishable = m_state == State::Ready && !m_finishing && captureState() == CaptureState::Acquiring;
    if (message.type == Type::CaptureProgress) {
        const auto progress = Capture::decodeProgress(message.data);
        const auto &previous = m_capture->progress;
        if (!progress || (previous && (progress->bytes <= previous->bytes || progress->total != previous->total)))
            return false;
        m_capture->progress = progress;
        if (publishable) {
            m_captureDeadline.start(qMax(1, m_options.captureTimeoutMs));
            emit captureProgress(m_capture->request, *progress);
        }
        return true;
    }
    if (message.type == Type::CaptureFailed) {
        const auto problem = Capture::decodeProblem(message.data);
        if (!problem)
            return false;
        m_capture->wireComplete = true;
        if (publishable)
            finishCapture({*problem, {}}, problem->error != Capture::Error::NoDevice
                                             && !Capture::requiresReconnect(*problem));
        return true;
    }
    if (message.type != Type::PageComplete || message.data.size() != 2)
        return false;
    const auto target = Capture::decodeTarget(message.data.value("target"_L1).toObject());
    const auto metadata = message.data.value("image"_L1);
    if (!target || *target != m_capture->job->target() || !metadata.isObject())
        return false;
    m_capture->wireComplete = true;
    if (!publishable)
        return true;

    m_capture->phase = CaptureState::Validating;
    m_captureDeadline.start(qMax(1, m_options.validationTimeoutMs));
    runIo(this, [job = m_capture->job, metadata = metadata.toObject(), progress = m_capture->progress] {
        auto result = job->validate(metadata);
        if (result.page && progress) {
            const auto bytes = result.page->image().bytes;
            if (bytes < progress->bytes || (progress->total && bytes != *progress->total))
                return Capture::Result{{Capture::Error::InvalidData, Capture::Stage::Validate, {}}, {}};
        }
        return result;
    }, [this, request = m_capture->request, session = m_session](const auto &result) {
        if (m_state == State::Ready && !m_finishing && captureState() == CaptureState::Validating
            && m_session == session && m_capture->request == request)
            finishCapture(result);
    });
    emit captureStateChanged(CaptureState::Validating);
    return true;
}

bool ScannerController::receiveCancellation(const Control::Message &message)
{
    if (captureState() != CaptureState::Cancelling || message.request != m_capture->cancelRequest)
        return false;
    const auto connected = message.data.value("connected"_L1);
    if (message.data.size() != 1 || !connected.isBool())
        return false;
    m_capture->wireComplete = true;
    m_capture->cancelRequest = 0;
    m_captureDeadline.stop();
    if (m_state != State::Ready || m_finishing)
        return true;
    const auto problem = *m_capture->cancellation;
    if (problem.error == Capture::Error::Timeout) {
        m_failure = Failure::CaptureTimeout;
        beginShutdown();
    } else {
        finishCapture({problem, {}}, connected.toBool());
    }
    return true;
}

void ScannerController::finishCapture(const Capture::Result &result, bool connected)
{
    const auto request = m_capture->request;
    m_captureDeadline.stop();
    m_capture.reset();
    if (!connected) {
        m_latestGeneration = 0;
        setDeviceState(DeviceState::Disconnected);
    }
    if (!m_capture)
        emit captureStateChanged(CaptureState::Idle);
    emit captureCompleted(request, result);
}

void ScannerController::pumpUpload()
{
    if (m_state != State::Ready || !m_device || m_device->upload.isEmpty())
        return;
    auto &device = *m_device;
    while (m_process->bytesToWrite() <= Control::MaxQueuedBytes - Control::MaxPayloadSize - Control::HeaderSize) {
        if (device.uploadOffset == device.upload.size()) {
            device.upload.clear();
            send(Control::Type::SetOptionCommit, device.request);
            return;
        }
        const auto data = Device::part(device.upload, device.uploadOffset);
        if (!send(Control::Type::SetOptionPart, device.request, data))
            return;
        device.uploadOffset += qMin(Device::PartBytes, device.upload.size() - device.uploadOffset);
    }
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
        if (m_state == State::Handshaking && !m_finishing) {
            m_deadline.stop();
            setState(State::Ready);
            if (m_state == State::Ready && m_recovery == Recovery::Starting) {
                m_recovery = Recovery::None;
                openDevice(m_knownDevice);
            }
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
    if (message.type == Type::CaptureProgress || message.type == Type::PageComplete
        || message.type == Type::CaptureFailed)
        return receiveCapture(message);
    if (message.type == Type::CaptureCancelled)
        return receiveCancellation(message);
    return receiveDevice(message);
}

bool ScannerController::receiveDevice(const Control::Message &message)
{
    using Control::Type;
    if (!m_device || message.request != m_device->request)
        return false;

    auto &device = *m_device;
    if (message.type == Type::DeviceOpened) {
        if (device.type != Type::OpenDevice || device.opened || !device.response.isEmpty())
            return false;
        device.opened = true;
        if (m_state == State::Ready && !m_finishing) {
            m_deviceDeadline.start(qMax(1, m_options.initializationTimeoutMs));
            setDeviceState(DeviceState::InitializingOptions);
        }
        return true;
    }
    if (message.type == Type::DevicePart)
        return device.upload.isEmpty() && Device::appendPart(device.response, message.data);
    if (message.type != Type::DeviceDone)
        return false;

    const auto reply = Device::decodeReply(device.response);
    if (!reply)
        return false;
    const bool success = reply->error == Device::Error::None;
    const bool expectsDevice = device.type == Type::OpenDevice ? success
        : device.wasConnected && (device.type != Type::CloseDevice || !success);
    if (reply->connected != expectsDevice || (device.type == Type::OpenDevice && success && !device.opened))
        return false;
    if (success && device.type == Type::Discover && !Device::validDeviceList(reply->data.value("devices"_L1)))
        return false;
    const bool snapshot = device.type == Type::OpenDevice || device.type == Type::ListOptions
        || device.type == Type::SetOption;
    if ((snapshot && success) || reply->data.contains("options"_L1)) {
        const int generation = reply->data.value("generation"_L1).toInt();
        if (!snapshot || generation <= m_latestGeneration || !Device::validSnapshot(reply->data))
            return false;
        m_latestGeneration = generation;
    }
    if (device.type == Type::CloseDevice && success) {
        m_knownDevice.clear();
        m_latestGeneration = 0;
    }
    m_device.reset();
    m_deviceDeadline.stop();
    if (m_state == State::Ready && !m_finishing) {
        setDeviceState(reply->connected ? DeviceState::Connected : DeviceState::Disconnected);
        emit deviceCompleted(message.request, *reply);
    }
    return true;
}

void ScannerController::deviceDeadlineExpired()
{
    if (m_deviceState == DeviceState::Connecting
        || (m_device && m_device->type == Control::Type::Discover))
        fail(Failure::ConnectionTimeout);
    else if (m_deviceState == DeviceState::InitializingOptions)
        fail(Failure::InitializationTimeout);
    else
        fail(Failure::DeviceOperationTimeout);
}

void ScannerController::setDeviceState(DeviceState state)
{
    if (m_deviceState == state)
        return;
    m_deviceState = state;
    emit deviceStateChanged(state);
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
        if (!m_killSent) {
            forceWorkerExit();
        } else if (m_process->state() != QProcess::NotRunning) {
            m_exitUnconfirmed = true;
            emit workerExitUnconfirmed();
        }
        break;
    default:
        break;
    }
}

void ScannerController::forceWorkerExit()
{
    m_killSent = true;
    m_process->kill();
    m_deadline.start(qMax(1, m_options.exitConfirmationTimeoutMs));
}

void ScannerController::fail(Failure failure, bool terminateFirst)
{
    if (m_state == State::Failed)
        return;
    if (m_failure == Failure::None)
        m_failure = failure;
    m_deadline.stop();
    m_frameDeadline.stop();
    m_deviceDeadline.stop();
    m_captureDeadline.stop();
    m_process->closeReadChannel(QProcess::StandardOutput);
    if (terminateFirst || failure == Failure::ShutdownTimeout) {
        m_process->terminate();
        m_deadline.start(qMax(1, m_options.terminateGraceMs));
    } else {
        forceWorkerExit();
    }
    setState(State::Failed);
    setDeviceState(DeviceState::Disconnected);
}

void ScannerController::finishRun()
{
    m_deadline.stop();
    m_frameDeadline.stop();
    m_deviceDeadline.stop();
    m_captureDeadline.stop();
    m_exitUnconfirmed = false;
    m_pings.clear();
    m_device.reset();
    if (m_capture) {
        const auto stage = captureState() == CaptureState::Preparing ? Capture::Stage::Prepare
            : captureState() == CaptureState::Validating ? Capture::Stage::Validate : Capture::Stage::Read;
        const auto problem = m_capture->cancellation.value_or(Capture::Problem{Capture::Error::Interrupted, stage, {}});
        finishCapture({problem, {}});
    }
    setDeviceState(DeviceState::Disconnected);
    if (m_state != State::Failed)
        setState(m_failure == Failure::None ? State::Stopped : State::Failed);
    if (m_recovery == Recovery::Starting)
        m_recovery = Recovery::None;
    m_finishing = false;
    m_active = false;
    if (m_recovery == Recovery::WaitingForExit)
        QTimer::singleShot(0, this, &ScannerController::startRecovery);
    emit settled();
}

void ScannerController::setState(State state)
{
    m_state = state;
    emit stateChanged(state);
}

} // namespace NanoScanStudio
