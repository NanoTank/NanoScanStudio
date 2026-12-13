// SPDX-License-Identifier: GPL-3.0-or-later
#include "controlprotocol.h"
#include "parentdeath.h"

#include <QCoreApplication>
#include <QSocketNotifier>

#include <array>
#include <cerrno>
#include <charconv>
#include <fcntl.h>
#include <limits>
#include <string_view>

namespace NanoScanStudio {
namespace {

bool setNonBlocking(int fd)
{
    const int flags = ::fcntl(fd, F_GETFL);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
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

class Worker
{
public:
    explicit Worker(QCoreApplication &application)
        : m_application(application)
    {
        m_output.setEnabled(false);
        QObject::connect(&m_input, &QSocketNotifier::activated, &m_input, [this] { readInput(); });
        QObject::connect(&m_output, &QSocketNotifier::activated, &m_output, [this] { flushOutput(); });
    }

private:
    enum class State { AwaitHello, Ready, Closing, Finished };

    void readInput()
    {
        std::array<char, Control::ReadChunkSize> bytes;
        const auto count = ::read(STDIN_FILENO, bytes.data(), bytes.size());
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
        if (m_state == State::Closing)
            m_input.setEnabled(false);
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
        if (m_state != State::Ready || message.session != m_session
            || m_lastRequest == std::numeric_limits<quint32>::max()
            || message.request != m_lastRequest + 1)
            return false;
        m_lastRequest = message.request;
        switch (message.type) {
        case Type::Ping:
            return queue(Type::Pong, message.request);
        case Type::Shutdown:
            m_state = State::Closing;
            return queue(Type::Stopped, message.request);
        default:
            return false;
        }
    }

    bool queue(Control::Type type, quint32 request)
    {
        const auto frame = Control::encode({type, m_session, request});
        if (frame.isEmpty() || m_pending.size() > Control::MaxQueuedBytes - frame.size()) {
            finish(Control::WorkerExit::ResourceLimit);
            return false;
        }
        m_pending.append(frame);
        return true;
    }

    void flushOutput()
    {
        while (!m_pending.isEmpty()) {
            const auto written = ::write(STDOUT_FILENO, m_pending.constData(), m_pending.size());
            if (written > 0) {
                m_pending.remove(0, written);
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
        m_output.setEnabled(false);
        if (m_state == State::Closing)
            finish(Control::WorkerExit::Clean);
    }

    void finish(Control::WorkerExit exitCode)
    {
        m_state = State::Finished;
        m_input.setEnabled(false);
        m_output.setEnabled(false);
        m_application.exit(static_cast<int>(exitCode));
    }

    QCoreApplication &m_application;
    QSocketNotifier m_input{STDIN_FILENO, QSocketNotifier::Read};
    QSocketNotifier m_output{STDOUT_FILENO, QSocketNotifier::Write};
    Control::Decoder m_decoder;
    QString m_session;
    QByteArray m_pending;
    quint32 m_lastRequest = 0;
    State m_state = State::AwaitHello;
};

} // namespace
} // namespace NanoScanStudio

int main(int argc, char **argv)
{
    using namespace NanoScanStudio;
    if (!checkParent(argc, argv))
        return static_cast<int>(Control::WorkerExit::InvalidParent);
    if (::signal(SIGPIPE, SIG_IGN) == SIG_ERR || !setNonBlocking(STDIN_FILENO) || !setNonBlocking(STDOUT_FILENO))
        return static_cast<int>(Control::WorkerExit::TransportError);

    QCoreApplication application(argc, argv);
    Worker worker(application);
    return application.exec();
}
