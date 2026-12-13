// SPDX-License-Identifier: GPL-3.0-or-later
#include "controlprotocol.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QtEndian>

#include <array>
#include <limits>
#include <utility>

namespace NanoScanStudio::Control {

bool validIdentifier(QStringView id)
{
    if (id.size() != 32)
        return false;
    for (const auto digit : id) {
        if ((digit < u'0' || digit > u'9') && (digit < u'a' || digit > u'f'))
            return false;
    }
    return true;
}

namespace {

using namespace Qt::StringLiterals;

constexpr std::array TypeNames{
    std::pair{Type::Hello, "hello"_L1},
    std::pair{Type::Ready, "ready"_L1},
    std::pair{Type::Ping, "ping"_L1},
    std::pair{Type::Pong, "pong"_L1},
    std::pair{Type::Shutdown, "shutdown"_L1},
    std::pair{Type::Stopped, "stopped"_L1},
    std::pair{Type::Discover, "discover"_L1},
    std::pair{Type::OpenDevice, "open-device"_L1},
    std::pair{Type::CloseDevice, "close-device"_L1},
    std::pair{Type::ListOptions, "list-options"_L1},
    std::pair{Type::SetOption, "set-option"_L1},
    std::pair{Type::SetOptionPart, "set-option-part"_L1},
    std::pair{Type::SetOptionCommit, "set-option-commit"_L1},
    std::pair{Type::DeviceOpened, "device-opened"_L1},
    std::pair{Type::DevicePart, "device-part"_L1},
    std::pair{Type::DeviceDone, "device-done"_L1},
    std::pair{Type::Capture, "capture"_L1},
    std::pair{Type::CaptureProgress, "capture-progress"_L1},
    std::pair{Type::PageComplete, "page-complete"_L1},
    std::pair{Type::CaptureFailed, "capture-failed"_L1},
    std::pair{Type::CancelCapture, "cancel-capture"_L1},
    std::pair{Type::CaptureCancelled, "capture-cancelled"_L1},
};

bool carriesData(Type type)
{
    return type == Type::OpenDevice || type == Type::SetOption || type == Type::SetOptionPart
        || type == Type::DevicePart || type == Type::Capture || type == Type::CaptureProgress
        || type == Type::PageComplete || type == Type::CaptureFailed
        || type == Type::CancelCapture || type == Type::CaptureCancelled;
}

int countMembers(const QJsonValue &value, int depth)
{
    if (depth > 8)
        return -1;
    int total = 0;
    if (value.isObject()) {
        const auto object = value.toObject();
        total = object.size();
        for (auto it = object.begin(); it != object.end(); ++it) {
            const auto children = countMembers(it.value(), depth + 1);
            if (children < 0)
                return -1;
            total += children;
        }
    } else if (value.isArray()) {
        const auto array = value.toArray();
        for (const auto &item : array) {
            const auto children = countMembers(item, depth + 1);
            if (children < 0)
                return -1;
            total += children;
        }
    }
    return total;
}

int countSeparators(QByteArrayView json)
{
    int members = 0;
    bool quoted = false;
    bool escaped = false;
    for (const char byte : json) {
        if (escaped) {
            escaped = false;
        } else if (quoted && byte == '\\') {
            escaped = true;
        } else if (byte == '"') {
            quoted = !quoted;
        } else if (!quoted && byte == ':') {
            ++members;
        }
    }
    return members;
}

DecodeError decode(const QByteArray &body, const Decoder::Receiver &receive)
{
    const auto object = parseObject(body);
    const auto version = object.value("version"_L1).toInteger();
    if (version <= 0)
        return DecodeError::InvalidMessage;
    if (version != Version)
        return DecodeError::UnsupportedVersion;

    const auto type = object.value("type"_L1).toString();
    auto session = object.value("session"_L1).toString();
    const auto request = object.value("request"_L1).toInteger();
    if (!validIdentifier(session) || request <= 0 || request > std::numeric_limits<quint32>::max())
        return DecodeError::InvalidMessage;

    for (const auto &[id, name] : TypeNames) {
        if (type == name) {
            const auto data = object.value("data"_L1);
            if (carriesData(id) ? (object.size() != 5 || !data.isObject() || data.toObject().isEmpty())
                                : object.size() != 4)
                return DecodeError::InvalidMessage;
            const Message message{id, std::move(session), static_cast<quint32>(request), data.toObject()};
            return receive(message) ? DecodeError::None : DecodeError::UnexpectedMessage;
        }
    }
    return DecodeError::InvalidMessage;
}

} // namespace

QJsonObject parseObject(const QByteArray &json)
{
    if (!QByteArrayView(json).isValidUtf8())
        return {};
    const auto document = QJsonDocument::fromJson(json);
    if (!document.isObject())
        return {};
    const auto object = document.object();
    // Qt collapses duplicate keys. Compare the parsed member count to the wire.
    if (countMembers(object, 0) != countSeparators(json))
        return {};
    return object;
}

QByteArray encode(const Message &message)
{
    if (!validIdentifier(message.session) || message.request == 0)
        return {};
    for (const auto &[id, name] : TypeNames) {
        if (id != message.type)
            continue;
        if (carriesData(id) == message.data.isEmpty())
            return {};
        QJsonObject object{
            {"version"_L1, Version},
            {"type"_L1, name},
            {"session"_L1, message.session},
            {"request"_L1, static_cast<qint64>(message.request)},
        };
        if (carriesData(id))
            object.insert("data"_L1, message.data);
        const auto body = QJsonDocument(object).toJson(QJsonDocument::Compact);
        if (body.size() > MaxPayloadSize)
            return {};
        QByteArray frame(HeaderSize, Qt::Uninitialized);
        qToBigEndian(static_cast<quint32>(body.size()), frame.data());
        frame.append(body);
        return frame;
    }
    return {};
}

DecodeError Decoder::feed(QByteArrayView bytes, const Receiver &receive)
{
    while (!bytes.empty()) {
        if (m_expected == 0) {
            const auto count = qMin(HeaderSize - m_header.size(), bytes.size());
            m_header.append(bytes.first(count));
            bytes = bytes.sliced(count);
            if (m_header.size() != HeaderSize)
                break;

            const auto length = qFromBigEndian<quint32>(m_header.constData());
            if (length == 0 || length > MaxPayloadSize)
                return DecodeError::InvalidLength;
            m_expected = length;
            m_header.clear();
        }

        const auto count = qMin(m_expected - m_body.size(), bytes.size());
        m_body.append(bytes.first(count));
        bytes = bytes.sliced(count);
        if (m_body.size() != m_expected)
            continue;

        const auto error = decode(m_body, receive);
        m_body.clear();
        m_expected = 0;
        if (error != DecodeError::None)
            return error;
    }
    return DecodeError::None;
}

bool Decoder::hasPartialFrame() const
{
    return m_expected != 0 || !m_header.isEmpty();
}

} // namespace NanoScanStudio::Control
