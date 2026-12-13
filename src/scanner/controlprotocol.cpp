// SPDX-License-Identifier: GPL-3.0-or-later
#include "controlprotocol.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <array>
#include <limits>
#include <utility>

namespace NanoScanStudio::Control {
namespace {

using namespace Qt::StringLiterals;

constexpr std::array TypeNames{
    std::pair{Type::Hello, "hello"_L1},
    std::pair{Type::Ready, "ready"_L1},
    std::pair{Type::Ping, "ping"_L1},
    std::pair{Type::Pong, "pong"_L1},
    std::pair{Type::Shutdown, "shutdown"_L1},
    std::pair{Type::Stopped, "stopped"_L1},
};

bool validSession(QStringView session)
{
    if (session.size() != 32)
        return false;
    for (const auto digit : session) {
        if ((digit < u'0' || digit > u'9') && (digit < u'a' || digit > u'f'))
            return false;
    }
    return true;
}

bool hasFourMembers(QByteArrayView json)
{
    // Qt collapses duplicate JSON keys. Count separators outside strings in
    // the already parsed, flat envelope to reject duplicates on the wire.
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
    return members == 4;
}

DecodeError decode(const QByteArray &body, const Decoder::Receiver &receive)
{
    if (!QByteArrayView(body).isValidUtf8())
        return DecodeError::InvalidMessage;
    const auto document = QJsonDocument::fromJson(body);
    if (!document.isObject())
        return DecodeError::InvalidMessage;

    const auto object = document.object();
    const auto version = object.value("version"_L1).toInteger();
    if (version <= 0)
        return DecodeError::InvalidMessage;
    if (version != Version)
        return DecodeError::UnsupportedVersion;

    const auto type = object.value("type"_L1).toString();
    auto session = object.value("session"_L1).toString();
    const auto request = object.value("request"_L1).toInteger();
    if (object.size() != 4 || !validSession(session) || !hasFourMembers(body)
        || request <= 0 || request > std::numeric_limits<quint32>::max())
        return DecodeError::InvalidMessage;

    for (const auto &[id, name] : TypeNames) {
        if (type == name) {
            const Message message{id, std::move(session), static_cast<quint32>(request)};
            return receive(message) ? DecodeError::None : DecodeError::UnexpectedMessage;
        }
    }
    return DecodeError::InvalidMessage;
}

} // namespace

QByteArray encode(const Message &message)
{
    if (!validSession(message.session) || message.request == 0)
        return {};
    for (const auto &[id, name] : TypeNames) {
        if (id != message.type)
            continue;
        const QJsonObject object{
            {"version"_L1, Version},
            {"type"_L1, name},
            {"session"_L1, message.session},
            {"request"_L1, static_cast<qint64>(message.request)},
        };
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
