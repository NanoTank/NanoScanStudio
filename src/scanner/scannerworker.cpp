// SPDX-License-Identifier: GPL-3.0-or-later
#include "controlprotocol.h"
#include "parentdeath.h"
#include "sanecancellation.h"
#include "sanesession.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMutex>
#include <QSocketNotifier>
#include <QThread>
#include <QTimer>

#include <array>
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <limits>
#include <string_view>
#include <utility>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

bool setNonBlocking(int fd)
{
    const int flags = ::fcntl(fd, F_GETFL);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

int reserveControlPipe(int fd, int nullMode)
{
    const int control = ::fcntl(fd, F_DUPFD_CLOEXEC, 3);
    if (control < 0)
        return -1;
    const int nullFd = ::open("/dev/null", nullMode | O_CLOEXEC);
    const bool ready = nullFd >= 0 && ::dup2(nullFd, fd) >= 0 && setNonBlocking(control);
    if (nullFd >= 0)
        ::close(nullFd);
    if (ready)
        return control;
    ::close(control);
    return -1;
}

bool checkParent(int argc, char **argv)
{
    constexpr std::string_view prefix = "--parent-pid=";
    if (argc != 2 || !std::string_view(argv[1]).starts_with(prefix))
        return false;
    std::string_view value = argv[1];
    value.remove_prefix(prefix.size());
    pid_t parent = 0;
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), parent);
    return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && armParentDeath(parent);
}

struct DeviceExecutor : QObject
{
    std::optional<SaneSession> session;
};

class Worker
{
public:
    Worker(QCoreApplication &application, int input, int output)
        : m_application(application)
        , m_input(input, QSocketNotifier::Read)
        , m_output(output, QSocketNotifier::Write)
    {
        m_output.setEnabled(false);
        m_progressTimer.setInterval(200);
        QObject::connect(&m_progressTimer, &QTimer::timeout, &m_callbacks, [this] { sendProgress(); });
        QObject::connect(&m_input, &QSocketNotifier::activated, &m_input, [this] { readInput(); });
        QObject::connect(&m_output, &QSocketNotifier::activated, &m_output, [this] { flushOutput(); });
        QObject::connect(&m_deviceThread, &QThread::finished, &m_callbacks, [this] {
            m_executor = nullptr;
            if (m_state == State::Finished)
                m_application.exit(static_cast<int>(m_exitCode));
            else
                flushOutput();
        });
    }

private:
    enum class State { AwaitHello, Ready, Closing, Finished };

    void readInput()
    {
        std::array<char, Control::ReadChunkSize> bytes;
        const auto count = ::read(m_input.socket(), bytes.data(), bytes.size());
        if (count < 0) {
            if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)
                finish(Control::WorkerExit::TransportError);
            return;
        }
        if (count == 0) {
            if (m_decoder.hasPartialFrame()) {
                finish(Control::WorkerExit::ProtocolError);
                return;
            }
            m_state = State::Closing;
        } else {
            const auto error = m_decoder.feed(QByteArrayView(bytes.data(), count), [this](const auto &message) {
                return receive(message);
            });
            if (m_state == State::Finished)
                return;
            if (error != Control::DecodeError::None || (m_state == State::Closing && m_decoder.hasPartialFrame())) {
                finish(error == Control::DecodeError::UnsupportedVersion
                           ? Control::WorkerExit::UnsupportedVersion : Control::WorkerExit::ProtocolError);
                return;
            }
        }
        if (m_state == State::Closing) {
            m_input.setEnabled(false);
            m_reply.clear();
            m_captureReply.reset();
            m_progressTimer.stop();
            stopExecutor();
        }
        flushOutput();
    }

    bool receive(const Control::Message &message)
    {
        using Control::Type;
        if (m_state == State::AwaitHello) {
            if (message.type != Type::Hello || message.request != 1)
                return false;
            m_session = message.session;
            m_lastRequest = message.request;
            m_state = State::Ready;
            return queue(Type::Ready, message.request);
        }
        if (m_state != State::Ready || message.session != m_session)
            return false;
        if (message.type == Type::SetOptionPart || message.type == Type::SetOptionCommit)
            return receiveValue(message);
        if (m_lastRequest == std::numeric_limits<quint32>::max()
            || message.request != m_lastRequest + 1)
            return false;
        m_lastRequest = message.request;
        switch (message.type) {
        case Type::Ping:
            return queue(Type::Pong, message.request);
        case Type::Shutdown:
            m_state = State::Closing;
            m_shutdownRequest = message.request;
            return true;
        case Type::CancelCapture:
            return cancelCapture(message);
        case Type::Capture: {
            const auto target = Capture::decodeTarget(message.data);
            if (m_deviceRequest || !target)
                return false;
            m_deviceRequest = m_lastCaptureRequest = message.request;
            m_acquisition = std::make_shared<SaneCancellation>();
            {
                const QMutexLocker lock(&m_progressMutex);
                m_progress.reset();
            }
            m_progressBytesSent = 0;
            m_progressTimer.start();
            dispatch(message.type, {}, {}, target, m_acquisition);
            return true;
        }
        default:
            return Device::isCommand(message.type) && beginDeviceCommand(message);
        }
    }

    bool beginDeviceCommand(const Control::Message &message)
    {
        using Control::Type;
        if (m_deviceRequest)
            return false;
        m_lastCaptureRequest = 0;
        const auto id = message.data.value(u"id"_s).toString();
        if (message.type == Type::OpenDevice && (message.data.size() != 1 || !Device::validDeviceId(id)))
            return false;
        std::optional<Device::Change> change;
        if (message.type == Type::SetOption) {
            change = Device::decodeChange(message.data);
            if (!change)
                return false;
        }
        m_deviceRequest = message.request;
        if (change && change->action == Device::Action::Value) {
            m_change = change;
            return true;
        }
        dispatch(message.type, id, change);
        return true;
    }

    bool receiveValue(const Control::Message &message)
    {
        if (!m_change || message.request != m_deviceRequest)
            return false;
        if (message.type == Control::Type::SetOptionPart)
            return Device::appendPart(m_value, message.data);
        const auto object = Control::parseObject(std::exchange(m_value, {}));
        if (object.size() != 1 || !object.contains(u"value"_s))
            return false;
        m_change->value = object.value(u"value"_s);
        dispatch(Control::Type::SetOption, {}, std::exchange(m_change, std::nullopt));
        return true;
    }

    void dispatch(Control::Type type, QString id, std::optional<Device::Change> change,
                  std::optional<Capture::Target> target = {}, std::shared_ptr<SaneCancellation> cancellation = {})
    {
        using Control::Type;
        if (!m_executor) {
            m_executor = new DeviceExecutor;
            m_executor->moveToThread(&m_deviceThread);
            QObject::connect(&m_deviceThread, &QThread::finished, m_executor, &QObject::deleteLater);
            m_deviceThread.start();
        }
        auto *executor = m_executor;
        const auto request = m_deviceRequest;
        QMetaObject::invokeMethod(executor, [this, executor, request, type, id = std::move(id),
                                            change = std::move(change), target = std::move(target),
                                            cancellation = std::move(cancellation)] {
            if (!executor->session)
                executor->session.emplace();
            auto &session = *executor->session;
            Device::Reply result;
            switch (type) {
            case Type::Capture: runCapture(session, *target, *cancellation); return;
            case Type::Discover: result = session.discover(); break;
            case Type::CloseDevice: result = session.close(); break;
            case Type::ListOptions: result = session.options(); break;
            case Type::SetOption: result = session.setOption(*change); break;
            case Type::OpenDevice:
                result = session.open(id);
                if (result.error == Device::Error::None) {
                    QMetaObject::invokeMethod(&m_callbacks, [this, request] {
                        if (m_state == State::Ready && queue(Type::DeviceOpened, request))
                            flushOutput();
                    }, Qt::QueuedConnection);
                    result = session.options();
                    if (result.error != Device::Error::None) {
                        session.close();
                        result.connected = false;
                    }
                }
                break;
            default:
                Q_UNREACHABLE();
            }
            auto bytes = Device::encodeReply(result);
            if (bytes.size() > Device::MaxTransferBytes)
                bytes = Device::encodeReply({Device::Error::ResourceLimit, result.saneStatus, result.connected, {}});
            QMetaObject::invokeMethod(&m_callbacks, [this, bytes = std::move(bytes)] {
                if (m_state != State::Ready)
                    return;
                m_reply = bytes;
                m_replyOffset = 0;
                flushOutput();
            }, Qt::QueuedConnection);
        }, Qt::QueuedConnection);
    }

    bool cancelCapture(const Control::Message &message)
    {
        const auto request = message.data.value("capture-request"_L1).toInteger();
        if (message.data.size() != 1 || !m_lastCaptureRequest || request != m_lastCaptureRequest)
            return false;
        m_lastCaptureRequest = 0;
        m_cancelRequest = message.request;
        m_progressTimer.stop();
        if (m_acquisition)
            m_acquisition->request();
        else
            queueCancellation();
        return true;
    }

    void queueCancellation()
    {
        m_captureReply = Control::Message{Control::Type::CaptureCancelled, m_session,
            std::exchange(m_cancelRequest, 0), {{"connected"_L1, m_captureConnected}}};
    }

    void runCapture(SaneSession &session, const Capture::Target &target, SaneCancellation &cancellation)
    {
        QElapsedTimer lastUpdate;
        const auto result = session.capture(target, cancellation, [&](Capture::Progress progress) {
            if (lastUpdate.isValid() && lastUpdate.elapsed() < 100)
                return;
            lastUpdate.start();
            const QMutexLocker lock(&m_progressMutex);
            m_progress = progress;
        });
        const auto *image = std::get_if<Capture::Image>(&result);
        if (!image && Capture::requiresReconnect(std::get<Capture::Problem>(result)))
            session.close();
        const auto type = image ? Control::Type::PageComplete : Control::Type::CaptureFailed;
        auto data = image ? QJsonObject{{"target"_L1, Capture::encodeTarget(target)},
                                        {"image"_L1, Capture::encodeImage(*image)}}
                          : Capture::encodeProblem(std::get<Capture::Problem>(result));
        QMetaObject::invokeMethod(&m_callbacks, [this, type, connected = session.isOpen(), data = std::move(data)] {
            m_acquisition.reset();
            if (m_state != State::Ready)
                return;
            m_progressTimer.stop();
            m_captureConnected = connected;
            if (m_cancelRequest)
                queueCancellation();
            else
                m_captureReply = Control::Message{type, m_session, m_deviceRequest, data};
            flushOutput();
        }, Qt::QueuedConnection);
    }

    void sendProgress()
    {
        if (m_pending.size() > Control::MaxQueuedBytes - Control::MaxPayloadSize - Control::HeaderSize)
            return;
        std::optional<Capture::Progress> progress;
        {
            const QMutexLocker lock(&m_progressMutex);
            progress = m_progress;
        }
        if (progress && progress->bytes > m_progressBytesSent) {
            m_progressBytesSent = progress->bytes;
            if (queue(Control::Type::CaptureProgress, m_deviceRequest, Capture::encodeProgress(*progress)))
                flushOutput();
        }
    }

    void stopExecutor()
    {
        if (!m_executor || m_executorStopping)
            return;
        m_executorStopping = true;
        if (m_acquisition)
            m_acquisition->request();
        QMetaObject::invokeMethod(m_executor, [executor = m_executor] {
            executor->session.reset();
            QThread::currentThread()->quit();
        }, Qt::QueuedConnection);
    }

    bool queue(Control::Type type, quint32 request, const QJsonObject &data = {})
    {
        const auto frame = Control::encode({type, m_session, request, data});
        if (frame.isEmpty() || m_pending.size() > Control::MaxQueuedBytes - frame.size()) {
            finish(Control::WorkerExit::ResourceLimit);
            return false;
        }
        m_pending.append(frame);
        return true;
    }

    void flushOutput()
    {
        if (m_state == State::Closing && !m_executor && m_shutdownRequest
            && m_pending.size() <= Control::MaxQueuedBytes - Control::MaxPayloadSize - Control::HeaderSize) {
            if (!queue(Control::Type::Stopped, std::exchange(m_shutdownRequest, 0)))
                return;
        }
        qsizetype quota = Control::MaxQueuedBytes;
        while (quota > 0) {
            if (m_pending.size() <= Control::MaxQueuedBytes - Control::MaxPayloadSize - Control::HeaderSize
                && m_captureReply) {
                if (!queue(m_captureReply->type, m_captureReply->request, m_captureReply->data))
                    return;
                m_deviceRequest = 0;
                m_captureReply.reset();
            }
            if (m_pending.size() <= Control::MaxQueuedBytes - Control::MaxPayloadSize - Control::HeaderSize
                && !m_reply.isEmpty()) {
                if (m_replyOffset < m_reply.size()) {
                    if (!queue(Control::Type::DevicePart, m_deviceRequest, Device::part(m_reply, m_replyOffset)))
                        return;
                    m_replyOffset += qMin(Device::PartBytes, m_reply.size() - m_replyOffset);
                } else {
                    if (!queue(Control::Type::DeviceDone, std::exchange(m_deviceRequest, 0)))
                        return;
                    m_reply.clear();
                }
            }
            if (m_pending.isEmpty())
                break;
            const auto written = ::write(m_output.socket(), m_pending.constData(), qMin(quota, m_pending.size()));
            if (written > 0) {
                m_pending.remove(0, written);
                quota -= written;
                continue;
            }
            if (written < 0 && errno == EINTR)
                continue;
            if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                m_output.setEnabled(true);
                return;
            }
            finish(Control::WorkerExit::TransportError);
            return;
        }
        m_output.setEnabled(!m_pending.isEmpty() || !m_reply.isEmpty() || m_captureReply
                            || (m_state == State::Closing && !m_executor && m_shutdownRequest));
        if (!m_output.isEnabled() && m_state == State::Closing && !m_executor)
            finish(Control::WorkerExit::Clean);
    }

    void finish(Control::WorkerExit exitCode)
    {
        m_state = State::Finished;
        m_input.setEnabled(false);
        m_output.setEnabled(false);
        m_progressTimer.stop();
        m_exitCode = exitCode;
        if (m_executor)
            stopExecutor();
        else
            m_application.exit(static_cast<int>(exitCode));
    }

    QCoreApplication &m_application;
    QSocketNotifier m_input;
    QSocketNotifier m_output;
    QObject m_callbacks;
    QTimer m_progressTimer;
    QThread m_deviceThread;
    DeviceExecutor *m_executor = nullptr;
    Control::Decoder m_decoder;
    QString m_session;
    QByteArray m_pending;
    QByteArray m_reply;
    QByteArray m_value;
    QMutex m_progressMutex;
    std::shared_ptr<SaneCancellation> m_acquisition;
    std::optional<Capture::Progress> m_progress;
    std::optional<Control::Message> m_captureReply;
    qint64 m_progressBytesSent = 0;
    qsizetype m_replyOffset = 0;
    std::optional<Device::Change> m_change;
    quint32 m_lastRequest = 0;
    quint32 m_deviceRequest = 0;
    quint32 m_lastCaptureRequest = 0;
    quint32 m_cancelRequest = 0;
    quint32 m_shutdownRequest = 0;
    bool m_executorStopping = false;
    bool m_captureConnected = false;
    Control::WorkerExit m_exitCode = Control::WorkerExit::Clean;
    State m_state = State::AwaitHello;
};

} // namespace
} // namespace NanoScanStudio

int main(int argc, char **argv)
{
    using namespace NanoScanStudio;
    if (!checkParent(argc, argv))
        return static_cast<int>(Control::WorkerExit::InvalidParent);
    // Keep driver stdio separate from the protocol. Helpers cannot inherit its descriptors.
    const int input = reserveControlPipe(STDIN_FILENO, O_RDONLY);
    const int output = reserveControlPipe(STDOUT_FILENO, O_WRONLY);
    if (::signal(SIGPIPE, SIG_IGN) == SIG_ERR || input < 0 || output < 0)
        return static_cast<int>(Control::WorkerExit::TransportError);

    QCoreApplication application(argc, argv);
    Worker worker(application, input, output);
    const int status = application.exec();
    // The device thread has already released libsane. Keep process teardown
    // from invoking exit handlers installed by dynamically loaded backends.
    ::_exit(status);
}
