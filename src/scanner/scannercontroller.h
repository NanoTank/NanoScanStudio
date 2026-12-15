// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"
#include "controlprotocol.h"
#include "deviceprotocol.h"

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
        int connectionTimeoutMs = 30000;
        int initializationTimeoutMs = 15000;
        int captureTimeoutMs = 120000;
        int validationTimeoutMs = 30000;
        int preparationTimeoutMs = 30000;
        int cancellationGraceMs = 2000;
        int exitConfirmationTimeoutMs = 2000;
    };

    enum class State { Idle, Starting, Handshaking, Ready, Stopping, Stopped, Failed };
    Q_ENUM(State)
    enum class DeviceState { Disconnected, Connecting, InitializingOptions, Connected, Closing };
    Q_ENUM(DeviceState)
    enum class CaptureState { Idle, Preparing, Acquiring, Validating, Cancelling };
    Q_ENUM(CaptureState)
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
        ConnectionTimeout,
        InitializationTimeout,
        DeviceOperationTimeout,
        CaptureTimeout,
        CancellationTimeout,
    };
    Q_ENUM(Failure)

    static constexpr qsizetype MaxPendingPings = 8;

    explicit ScannerController(Options options, QObject *parent = nullptr);
    ~ScannerController() override;

    State state() const { return m_state; }
    Failure failure() const { return m_failure; }
    DeviceState deviceState() const { return m_deviceState; }
    CaptureState captureState() const;
    QString sessionId() const { return m_session; }
    bool isSettled() const { return !m_active; }
    bool isWorkerExitUnconfirmed() const { return m_exitUnconfirmed; }
    std::shared_ptr<const Capture::JobStore> captureStore() const { return m_jobStore; }

    bool start();
    void stop();
    bool reconnect();
    std::optional<quint32> ping();
    std::optional<quint32> discoverDevices();
    std::optional<quint32> openDevice(const QString &id);
    std::optional<quint32> closeDevice();
    std::optional<quint32> listOptions();
    std::optional<quint32> setOption(const Device::OptionReference &option, Device::Action action,
                                     const QJsonValue &value = QJsonValue::Undefined);
    std::optional<quint64> capture();
    bool cancelCapture();

signals:
    void stateChanged(State state);
    void pingCompleted(quint32 request);
    void deviceStateChanged(DeviceState state);
    void deviceCompleted(quint32 request, const Device::Reply &reply);
    void captureStateChanged(CaptureState state);
    void captureProgress(quint64 request, const Capture::Progress &progress);
    void captureCompleted(quint64 request, const Capture::Result &result);
    void workerExitUnconfirmed();
    void settled();

private:
    enum class Recovery { None, WaitingForExit, Starting };
    void beginShutdown();
    void startRecovery();
    void processStarted();
    void processError(QProcess::ProcessError error);
    void processFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void readOutput();
    void deadlineExpired();
    bool receive(const Control::Message &message);
    bool receiveDevice(const Control::Message &message);
    bool receiveCapture(const Control::Message &message);
    bool receiveCancellation(const Control::Message &message);
    void startJobStore();
    void prepareCapture();
    void finishCapture(const Capture::Result &result, bool connected = true);
    void beginCaptureCancellation(Capture::Error reason);
    void captureDeadlineExpired();
    bool send(Control::Type type, quint32 request, const QJsonObject &data = {});
    std::optional<quint32> beginDevice(Control::Type type, const QJsonObject &data = {},
                                       QByteArray upload = {});
    void pumpUpload();
    void deviceDeadlineExpired();
    void setDeviceState(DeviceState state);
    void setState(State state);
    void fail(Failure failure, bool terminateFirst = false);
    void forceWorkerExit();
    void finishRun();

    Options m_options;
    QProcess *m_process;
    QTimer m_deadline;
    QTimer m_frameDeadline;
    QTimer m_deviceDeadline;
    QTimer m_captureDeadline;
    Control::Decoder m_decoder;
    QQueue<quint32> m_pings;
    QString m_session;
    QString m_knownDevice;
    struct DeviceRequest
    {
        Control::Type type;
        quint32 request;
        QByteArray upload;
        qsizetype uploadOffset = 0;
        QByteArray response;
        bool opened = false;
        bool wasConnected = false;
    };
    std::optional<DeviceRequest> m_device;
    struct CaptureRequest
    {
        quint64 request;
        quint32 wireRequest = 0;
        CaptureState phase = CaptureState::Preparing;
        std::shared_ptr<Capture::Job> job;
        std::optional<Capture::Progress> progress;
        std::optional<Capture::Problem> cancellation;
        quint32 cancelRequest = 0;
        bool wireComplete = false;
    };
    std::optional<CaptureRequest> m_capture;
    quint64 m_lastCapture = 0;
    std::shared_ptr<Capture::JobStore> m_jobStore;
    bool m_jobStoreStarting = false;
    quint32 m_lastRequest = 0;
    quint32 m_shutdownRequest = 0;
    int m_latestGeneration = 0;
    State m_state = State::Idle;
    DeviceState m_deviceState = DeviceState::Disconnected;
    Failure m_failure = Failure::None;
    Recovery m_recovery = Recovery::None;
    bool m_active = false;
    bool m_finishing = false;
    bool m_readyReceived = false;
    bool m_shutdownReceived = false;
    bool m_killSent = false;
    bool m_exitUnconfirmed = false;
};

} // namespace NanoScanStudio
