// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "controlprotocol.h"

#include <QMetaType>

#include <optional>

namespace NanoScanStudio::Device {

inline constexpr qsizetype MaxTransferBytes = 4 * 1024 * 1024;
inline constexpr qsizetype PartBytes = 32 * 1024;
inline constexpr qsizetype MaxDeviceId = 4096;
inline constexpr int MaxOptionWords = 65536;
inline constexpr int MaxOptionString = 65536;
inline constexpr int MaxEntries = 4096;

enum class Error {
    None, BackendUnavailable, DeviceUnavailable, Busy, AccessDenied, Unsupported,
    BackendError, InvalidOption, Inactive, ReadOnly, InvalidValue, StaleGeneration,
    NoDevice, ResourceLimit,
};
enum class Action { Value, Automatic, Activate };

struct OptionReference
{
    QString session;
    int generation = 0;
    int index = 0;
};

struct Change
{
    int generation;
    int index;
    Action action;
    QJsonValue value;
};

struct Reply
{
    Error error = Error::None;
    std::optional<int> saneStatus;
    bool connected = false;
    QJsonObject data = {};
};

bool validDeviceId(QStringView id);
bool validUploadValue(const QJsonValue &value);
bool isCommand(Control::Type type);
QJsonObject encodeChange(const OptionReference &option, Action action);
std::optional<Change> decodeChange(const QJsonObject &object);
QJsonObject part(const QByteArray &bytes, qsizetype offset);
bool appendPart(QByteArray &bytes, const QJsonObject &object);
QByteArray encodeReply(const Reply &reply);
std::optional<Reply> decodeReply(const QByteArray &bytes);
bool validDeviceList(const QJsonValue &value);
bool validSnapshot(const QJsonObject &data);

} // namespace NanoScanStudio::Device

Q_DECLARE_METATYPE(NanoScanStudio::Device::Reply)
