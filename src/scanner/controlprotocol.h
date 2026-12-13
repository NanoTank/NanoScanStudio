// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QJsonObject>
#include <QString>

#include <functional>

namespace NanoScanStudio::Control {

inline constexpr int Version = 1;
inline constexpr qsizetype HeaderSize = 4;
inline constexpr qsizetype MaxPayloadSize = 64 * 1024;
inline constexpr qsizetype MaxQueuedBytes = 2 * (HeaderSize + MaxPayloadSize);
inline constexpr qsizetype ReadChunkSize = 8 * 1024;

enum class Type {
    Hello, Ready, Ping, Pong, Shutdown, Stopped,
    Discover, OpenDevice, CloseDevice, ListOptions, SetOption, SetOptionPart, SetOptionCommit,
    DeviceOpened, DevicePart, DeviceDone,
    Capture, CaptureProgress, PageComplete, CaptureFailed,
    CancelCapture, CaptureCancelled,
};
enum class DecodeError { None, InvalidLength, InvalidMessage, UnsupportedVersion, UnexpectedMessage };
enum class WorkerExit {
    Clean, InvalidParent, ProtocolError, TransportError, UnsupportedVersion, ResourceLimit,
};

struct Message
{
    Type type;
    QString session;
    quint32 request;
    QJsonObject data = {};
};

bool validIdentifier(QStringView id);

// Decodes an object with unique keys and bounded nesting.
QJsonObject parseObject(const QByteArray &json);

// Encodes one typed message. An empty result means the envelope was invalid.
QByteArray encode(const Message &message);

class Decoder
{
public:
    using Receiver = std::function<bool(const Message &)>;

    // Stops at the first error. Callers must close or replace the failed channel.
    DecodeError feed(QByteArrayView bytes, const Receiver &receive);
    bool hasPartialFrame() const;

private:
    QByteArray m_header;
    QByteArray m_body;
    qsizetype m_expected = 0;
};

} // namespace NanoScanStudio::Control
