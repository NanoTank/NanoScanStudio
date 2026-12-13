// SPDX-License-Identifier: GPL-3.0-or-later
#include "deviceprotocol.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <limits>

namespace NanoScanStudio::Device {

using namespace Qt::StringLiterals;

bool validDeviceId(QStringView id)
{
    return !id.isEmpty() && id.size() <= MaxDeviceId && !id.contains(QChar::Null)
        && QString::fromLatin1(id.toLatin1()) == id;
}

bool validUploadValue(const QJsonValue &value)
{
    if (value.isString())
        return value.toString().size() < MaxOptionString;
    if (value.isArray()) {
        const auto array = value.toArray();
        if (array.size() > MaxOptionWords)
            return false;
        for (const auto &entry : array) {
            if (!entry.isDouble())
                return false;
        }
        return true;
    }
    return value.isBool() || value.isDouble() || value.isNull();
}

bool isCommand(Control::Type type)
{
    using Control::Type;
    return type == Type::Discover || type == Type::OpenDevice || type == Type::CloseDevice
        || type == Type::ListOptions || type == Type::SetOption;
}

QJsonObject encodeChange(const OptionReference &option, Action action)
{
    return {{"generation"_L1, option.generation}, {"index"_L1, option.index},
            {"action"_L1, static_cast<int>(action)}};
}

std::optional<Change> decodeChange(const QJsonObject &object)
{
    const int generation = object.value("generation"_L1).toInt();
    const int index = object.value("index"_L1).toInt(-1);
    const int action = object.value("action"_L1).toInt(-1);
    if (object.size() != 3 || generation <= 0 || index < 0
        || action < 0 || action > static_cast<int>(Action::Activate))
        return std::nullopt;
    return Change{generation, index, static_cast<Action>(action), QJsonValue::Undefined};
}

QJsonObject part(const QByteArray &bytes, qsizetype offset)
{
    const auto block = bytes.sliced(offset, qMin(PartBytes, bytes.size() - offset)).toBase64();
    return {{"offset"_L1, static_cast<qint64>(offset)}, {"block"_L1, QString::fromLatin1(block)}};
}

bool appendPart(QByteArray &bytes, const QJsonObject &object)
{
    const auto offset = object.value("offset"_L1).toInteger(-1);
    const auto block = object.value("block"_L1).toString();
    if (object.size() != 2 || offset != bytes.size() || block.isEmpty()
        || block.size() > 4 * ((PartBytes + 2) / 3))
        return false;
    const auto encoded = block.toLatin1();
    auto decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded || decoded.decoded.isEmpty() || decoded.decoded.size() > PartBytes
        || decoded.decoded.toBase64() != encoded || decoded.decoded.size() > MaxTransferBytes - bytes.size())
        return false;
    bytes.append(decoded.decoded);
    return true;
}

QByteArray encodeReply(const Reply &reply)
{
    const QJsonObject object{{"error"_L1, static_cast<int>(reply.error)},
                             {"sane-status"_L1, reply.saneStatus ? QJsonValue(*reply.saneStatus) : QJsonValue()},
                             {"connected"_L1, reply.connected}, {"data"_L1, reply.data}};
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

std::optional<Reply> decodeReply(const QByteArray &bytes)
{
    const auto object = Control::parseObject(bytes);
    const int error = object.value("error"_L1).toInt(-1);
    const auto connected = object.value("connected"_L1);
    const auto status = object.value("sane-status"_L1);
    const auto data = object.value("data"_L1);
    if (object.size() != 4 || error < 0 || error > static_cast<int>(Error::ResourceLimit)
        || !connected.isBool() || !data.isObject() || (!status.isNull() && status.toInt(-1) < 0))
        return std::nullopt;
    return Reply{static_cast<Error>(error), status.isNull() ? std::nullopt : std::optional(status.toInt()),
                 connected.toBool(), data.toObject()};
}

bool validDeviceList(const QJsonValue &value)
{
    if (!value.isArray() || value.toArray().size() > MaxEntries)
        return false;
    for (const auto &entry : value.toArray()) {
        const auto device = entry.toObject();
        if (device.size() != 4 || !validDeviceId(device.value("id"_L1).toString())
            || !device.value("vendor"_L1).isString() || !device.value("model"_L1).isString()
            || !device.value("type"_L1).isString())
            return false;
    }
    return true;
}

bool validSnapshot(const QJsonObject &data)
{
    const auto records = data.value("options"_L1);
    if (!records.isArray() || data.value("generation"_L1).toInt() <= 0
        || data.value("parameter-revision"_L1).toInt(-1) < 0)
        return false;
    const auto options = records.toArray();
    if (options.isEmpty() || options.size() > MaxEntries)
        return false;
    int index = 0;
    for (const auto &entry : options) {
        const auto option = entry.toObject();
        if (option.value("index"_L1).toInt(-1) != index++)
            return false;
        for (const auto name : {"name"_L1, "title"_L1, "description"_L1, "type"_L1, "unit"_L1}) {
            if (!option.value(name).isString())
                return false;
        }
        for (const auto name : {"size"_L1, "capabilities"_L1, "type-code"_L1, "unit-code"_L1}) {
            const auto number = option.value(name).toInteger(std::numeric_limits<qint64>::min());
            if (number < std::numeric_limits<qint32>::min() || number > std::numeric_limits<qint32>::max())
                return false;
        }
        for (const auto name : {"active"_L1, "readable"_L1, "writable"_L1, "automatic"_L1}) {
            if (!option.value(name).isBool())
                return false;
        }
        const auto constraint = option.value("constraint"_L1).toObject();
        const auto kind = constraint.value("kind"_L1).toString();
        if (kind.isEmpty() || !constraint.value("code"_L1).isDouble())
            return false;
        if ((kind == "words"_L1 || kind == "strings"_L1) && !constraint.value("values"_L1).isArray())
            return false;
        const auto value = option.value("value"_L1);
        if (!value.isUndefined() && (!validUploadValue(value) || option.value("read-status"_L1).toInt(-1) != 0))
            return false;
    }
    return true;
}

} // namespace NanoScanStudio::Device
