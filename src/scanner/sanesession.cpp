// SPDX-License-Identifier: GPL-3.0-or-later
#include "sanesession.h"

#include <QJsonArray>
#include <QJsonDocument>

#include <cstring>
#include <limits>
#include <vector>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;
using Device::Action;
using Device::Error;

constexpr int MaxOptions = Device::MaxEntries;
constexpr int MaxDevices = Device::MaxEntries;
constexpr int MaxWords = Device::MaxOptionWords;
constexpr int MaxString = Device::MaxOptionString;
constexpr int MaxText = 16384;
constexpr SANE_Int WordSize = sizeof(SANE_Word);

QString text(const char *string)
{
    if (!string)
        return {};
    const QByteArrayView bytes(string, ::strnlen(string, MaxText));
    return bytes.isValidUtf8() ? QString::fromUtf8(bytes) : QString::fromLatin1(bytes);
}

QString opaque(const char *string, qsizetype limit)
{
    if (!string)
        return {};
    const auto length = qsizetype(::strnlen(string, limit));
    return length < limit ? QString::fromLatin1(string, length) : QString{};
}

bool validValueSize(const SANE_Option_Descriptor &d)
{
    switch (d.type) {
    case SANE_TYPE_BOOL: return d.size == WordSize;
    case SANE_TYPE_INT:
    case SANE_TYPE_FIXED: return d.size > 0 && d.size % WordSize == 0 && d.size / WordSize <= MaxWords;
    case SANE_TYPE_STRING: return d.size > 0 && d.size <= MaxString;
    default: return false;
    }
}

QString typeName(SANE_Value_Type type)
{
    switch (type) {
    case SANE_TYPE_BOOL: return u"bool"_s;
    case SANE_TYPE_INT: return u"int"_s;
    case SANE_TYPE_FIXED: return u"fixed"_s;
    case SANE_TYPE_STRING: return u"string"_s;
    case SANE_TYPE_BUTTON: return u"button"_s;
    case SANE_TYPE_GROUP: return u"group"_s;
    }
    return u"unknown"_s;
}

QString unitName(SANE_Unit unit)
{
    switch (unit) {
    case SANE_UNIT_NONE: return u"none"_s;
    case SANE_UNIT_PIXEL: return u"pixel"_s;
    case SANE_UNIT_BIT: return u"bit"_s;
    case SANE_UNIT_MM: return u"mm"_s;
    case SANE_UNIT_DPI: return u"dpi"_s;
    case SANE_UNIT_PERCENT: return u"percent"_s;
    case SANE_UNIT_MICROSECOND: return u"microsecond"_s;
    }
    return u"unknown"_s;
}

std::optional<QJsonObject> constraint(const SANE_Option_Descriptor &d)
{
    QJsonObject result{{"code"_L1, static_cast<int>(d.constraint_type)}};
    switch (d.constraint_type) {
    case SANE_CONSTRAINT_NONE:
        result.insert("kind"_L1, "none"_L1);
        break;
    case SANE_CONSTRAINT_RANGE: {
        if (!d.constraint.range)
            return std::nullopt;
        const auto range = *d.constraint.range;
        result.insert("kind"_L1, "range"_L1);
        result.insert("min"_L1, range.min);
        result.insert("max"_L1, range.max);
        result.insert("quant"_L1, range.quant);
        break;
    }
    case SANE_CONSTRAINT_WORD_LIST: {
        const auto *list = d.constraint.word_list;
        if (!list || list[0] < 0 || list[0] > MaxWords)
            return std::nullopt;
        QJsonArray values;
        for (SANE_Word i = 1; i <= list[0]; ++i)
            values.append(list[i]);
        result.insert("kind"_L1, "words"_L1);
        result.insert("values"_L1, values);
        break;
    }
    case SANE_CONSTRAINT_STRING_LIST: {
        const auto *list = d.constraint.string_list;
        if (!list)
            return std::nullopt;
        QJsonArray values;
        qsizetype bytes = 0;
        int i = 0;
        for (; i < MaxOptions && list[i]; ++i) {
            const auto value = opaque(list[i], MaxString);
            if (value.isNull() || (bytes += value.size()) > Device::MaxTransferBytes / 4)
                return std::nullopt;
            values.append(value);
        }
        if (i == MaxOptions)
            return std::nullopt;
        result.insert("kind"_L1, "strings"_L1);
        result.insert("values"_L1, values);
        break;
    }
    default:
        result.insert("kind"_L1, "unknown"_L1);
    }
    return result;
}

std::vector<SANE_Word> bufferFor(const SANE_Option_Descriptor &d)
{
    return std::vector<SANE_Word>((d.size + WordSize - 1) / WordSize);
}

QJsonValue fromBuffer(const SANE_Option_Descriptor &d, const std::vector<SANE_Word> &buffer)
{
    if (d.type == SANE_TYPE_BOOL)
        return buffer[0] != SANE_FALSE;
    if (d.type == SANE_TYPE_STRING) {
        const auto string = opaque(reinterpret_cast<const char *>(buffer.data()), d.size);
        return string.isNull() ? QJsonValue(QJsonValue::Undefined) : QJsonValue(string);
    }
    if (buffer.size() == 1)
        return buffer[0];
    QJsonArray values;
    for (const auto word : buffer)
        values.append(word);
    return values;
}

bool toBuffer(const SANE_Option_Descriptor &d, const QJsonValue &value, std::vector<SANE_Word> &buffer)
{
    if (d.type == SANE_TYPE_BOOL) {
        if (!value.isBool())
            return false;
        buffer[0] = value.toBool() ? SANE_TRUE : SANE_FALSE;
        return true;
    }
    if (d.type == SANE_TYPE_STRING) {
        if (!value.isString())
            return false;
        const auto string = value.toString();
        const auto bytes = string.toLatin1();
        if (bytes.size() >= d.size || bytes.contains('\0') || QString::fromLatin1(bytes) != string)
            return false;
        std::memcpy(buffer.data(), bytes.constData(), bytes.size() + 1);
        return true;
    }
    const auto setWord = [](SANE_Word &out, const QJsonValue &input) {
        const qint64 word = input.toInteger(std::numeric_limits<qint64>::min());
        if (word < std::numeric_limits<SANE_Word>::min() || word > std::numeric_limits<SANE_Word>::max())
            return false;
        out = static_cast<SANE_Word>(word);
        return true;
    };
    if (buffer.size() == 1)
        return setWord(buffer[0], value);
    const auto list = value.toArray();
    if (list.size() != qsizetype(buffer.size()))
        return false;
    for (qsizetype i = 0; i < list.size(); ++i) {
        if (!setWord(buffer[i], list.at(i)))
            return false;
    }
    return true;
}

QJsonObject optionDescriptor(int index, const SANE_Option_Descriptor &d)
{
    const bool active = SANE_OPTION_IS_ACTIVE(d.cap);
    const bool readable = active && validValueSize(d) && (d.cap & SANE_CAP_SOFT_DETECT);
    const auto bounds = constraint(d);
    const bool writable = index != 0 && active && SANE_OPTION_IS_SETTABLE(d.cap)
        && (validValueSize(d) || d.type == SANE_TYPE_BUTTON) && bounds.has_value();
    return {{"index"_L1, index}, {"name"_L1, opaque(d.name, MaxText)}, {"title"_L1, text(d.title)},
                       {"description"_L1, text(d.desc)}, {"type"_L1, typeName(d.type)},
                       {"type-code"_L1, static_cast<int>(d.type)}, {"unit"_L1, unitName(d.unit)},
                       {"unit-code"_L1, static_cast<int>(d.unit)}, {"size"_L1, d.size},
                       {"capabilities"_L1, d.cap}, {"active"_L1, active}, {"readable"_L1, readable},
                       {"writable"_L1, writable}, {"automatic"_L1, bool(d.cap & SANE_CAP_AUTOMATIC)},
                       {"constraint"_L1, bounds.value_or(QJsonObject{
                           {"code"_L1, static_cast<int>(d.constraint_type)}, {"kind"_L1, "unavailable"_L1}})}};
}

QJsonObject missingDescriptor(int index)
{
    const SANE_Option_Descriptor placeholder{nullptr, nullptr, nullptr, SANE_TYPE_GROUP,
                                             SANE_UNIT_NONE, 0, SANE_CAP_INACTIVE,
                                             SANE_CONSTRAINT_NONE, {}};
    auto descriptor = optionDescriptor(index, placeholder);
    descriptor.insert("available"_L1, false);
    return descriptor;
}

bool canAdd(const QJsonObject &item, qsizetype &bytes)
{
    bytes += QJsonDocument(item).toJson(QJsonDocument::Compact).size() + 1;
    return bytes <= Device::MaxTransferBytes - 1024;
}

} // namespace

SaneSession::~SaneSession()
{
    release();
}

void SaneSession::release()
{
    if (m_handle)
        sane_close(m_handle);
    if (m_initialized)
        sane_exit();
    m_handle = nullptr;
    m_initialized = false;
    m_snapshotValid = false;
    m_descriptors = {};
}

SANE_Status SaneSession::initialize()
{
    if (m_initialized)
        return SANE_STATUS_GOOD;
    const auto status = sane_init(nullptr, nullptr);
    m_initialized = status == SANE_STATUS_GOOD;
    return status;
}

Device::Reply SaneSession::reply(Error error, std::optional<int> status) const
{
    return {error, status, m_handle != nullptr, {}};
}

Device::Reply SaneSession::backendError(SANE_Status status, Error fallback) const
{
    switch (status) {
    case SANE_STATUS_DEVICE_BUSY: return reply(Error::Busy, status);
    case SANE_STATUS_ACCESS_DENIED: return reply(Error::AccessDenied, status);
    case SANE_STATUS_UNSUPPORTED: return reply(Error::Unsupported, status);
    case SANE_STATUS_NO_MEM: return reply(Error::ResourceLimit, status);
    default: return reply(fallback, status);
    }
}

Device::Reply SaneSession::discover()
{
    if (const auto status = initialize(); status != SANE_STATUS_GOOD)
        return backendError(status, Error::BackendUnavailable);
    const SANE_Device **devices = nullptr;
    const auto status = sane_get_devices(&devices, SANE_FALSE);
    if (status != SANE_STATUS_GOOD)
        return backendError(status, Error::BackendError);
    if (!devices)
        return reply(Error::BackendError);
    qsizetype bytes = 0;
    QJsonArray result;
    for (int i = 0; i < MaxDevices; ++i) {
        const auto *device = devices[i];
        if (!device) {
            auto response = reply(Error::None, status);
            response.data.insert("devices"_L1, result);
            return response;
        }
        const auto id = opaque(device->name, Device::MaxDeviceId + 1);
        if (!Device::validDeviceId(id))
            return reply(Error::BackendError);
        QJsonObject record{{"id"_L1, id}, {"vendor"_L1, text(device->vendor)},
                           {"model"_L1, text(device->model)}, {"type"_L1, text(device->type)}};
        if (!canAdd(record, bytes))
            return reply(Error::ResourceLimit);
        result.append(record);
    }
    return reply(Error::ResourceLimit);
}

Device::Reply SaneSession::open(const QString &id)
{
    if (m_handle)
        return reply(Error::Busy);
    if (m_parameterRevision == std::numeric_limits<int>::max())
        return reply(Error::ResourceLimit);
    if (const auto status = initialize(); status != SANE_STATUS_GOOD)
        return backendError(status, Error::BackendUnavailable);

    SANE_Handle handle = nullptr;
    const auto status = sane_open(id.toLatin1().constData(), &handle);
    if (status != SANE_STATUS_GOOD)
        return backendError(status, Error::DeviceUnavailable);
    if (!handle)
        return reply(Error::BackendError);
    m_handle = handle;
    m_snapshotValid = false;
    ++m_parameterRevision;
    return reply(Error::None, status);
}

Device::Reply SaneSession::close()
{
    if (!m_handle)
        return reply(Error::NoDevice);
    release();
    return reply();
}

Device::Reply SaneSession::options()
{
    if (!m_handle)
        return reply(Error::NoDevice);
    m_snapshotValid = false;
    if (m_generation == std::numeric_limits<int>::max())
        return reply(Error::ResourceLimit);
    const auto *countDescriptor = sane_get_option_descriptor(m_handle, 0);
    // The standard defines option zero as the count. Some backends do not
    // advertise its normal read capability or word size on the descriptor.
    if (countDescriptor && (countDescriptor->size < 0 || countDescriptor->size > MaxWords * WordSize)) {
        auto failure = reply(Error::BackendError);
        failure.data.insert("stage"_L1, "option-count-descriptor"_L1);
        return failure;
    }
    const int countBytes = countDescriptor ? qMax(WordSize, countDescriptor->size) : WordSize;
    std::vector<SANE_Word> countBuffer((countBytes + WordSize - 1) / WordSize);
    const auto status = sane_control_option(m_handle, 0, SANE_ACTION_GET_VALUE, countBuffer.data(), nullptr);
    if (status != SANE_STATUS_GOOD)
        return backendError(status, Error::BackendError);
    const auto count = countBuffer.front();
    if (count < 1 || count > MaxOptions)
        return reply(Error::ResourceLimit);
    qsizetype bytes = 0;
    QJsonArray result;
    QJsonArray descriptors;
    for (int i = 0; i < count; ++i) {
        const auto *descriptor = sane_get_option_descriptor(m_handle, i);
        const auto snapshot = descriptor ? std::optional(*descriptor) : std::nullopt;
        auto record = snapshot ? optionDescriptor(i, *snapshot) : missingDescriptor(i);
        descriptors.append(record);
        if (i == 0) {
            record.insert("readable"_L1, true);
            record.insert("read-status"_L1, static_cast<int>(status));
            record.insert("value"_L1, count);
        } else if (snapshot && record.value("readable"_L1).toBool()) {
            auto buffer = bufferFor(*snapshot);
            const auto readStatus = sane_control_option(m_handle, i, SANE_ACTION_GET_VALUE, buffer.data(), nullptr);
            record.insert("read-status"_L1, static_cast<int>(readStatus));
            if (readStatus == SANE_STATUS_GOOD)
                record.insert("value"_L1, fromBuffer(*snapshot, buffer));
        }
        if (!canAdd(record, bytes))
            return reply(Error::ResourceLimit);
        result.append(record);
    }
    m_count = count;
    m_descriptors = std::move(descriptors);
    m_snapshotValid = true;
    auto response = reply(Error::None, status);
    response.data = {{"generation"_L1, ++m_generation}, {"parameter-revision"_L1, m_parameterRevision},
                     {"options"_L1, result}};
    return response;
}

Device::Reply SaneSession::setOption(const Device::Change &change)
{
    if (!m_handle)
        return reply(Error::NoDevice);
    if (!m_snapshotValid || change.generation != m_generation)
        return reply(Error::StaleGeneration);
    if (change.index < 0 || change.index >= m_count)
        return reply(Error::InvalidOption);
    const auto *descriptor = sane_get_option_descriptor(m_handle, change.index);
    if (!descriptor)
        return reply(Error::InvalidOption);
    const auto d = *descriptor;
    const auto current = optionDescriptor(change.index, d);
    if (current != m_descriptors.at(change.index).toObject()) {
        m_snapshotValid = false;
        return reply(Error::StaleGeneration);
    }
    if (!SANE_OPTION_IS_ACTIVE(d.cap))
        return reply(Error::Inactive);
    if (change.index == 0 || !SANE_OPTION_IS_SETTABLE(d.cap))
        return reply(Error::ReadOnly);
    if (!current.value("writable"_L1).toBool())
        return reply(Error::Unsupported);
    if (m_parameterRevision == std::numeric_limits<int>::max())
        return reply(Error::ResourceLimit);

    std::vector<SANE_Word> buffer;
    if (change.action == Action::Value) {
        if (!validValueSize(d))
            return reply(Error::Unsupported);
        buffer = bufferFor(d);
        if (!toBuffer(d, change.value, buffer))
            return reply(Error::InvalidValue);
    } else if (change.action == Action::Automatic) {
        if (!validValueSize(d) || !(d.cap & SANE_CAP_AUTOMATIC))
            return reply(Error::Unsupported);
    } else if (d.type != SANE_TYPE_BUTTON) {
        return reply(Error::Unsupported);
    }

    const auto name = opaque(d.name, MaxText);
    SANE_Int flags = 0;
    const auto action = change.action == Action::Automatic ? SANE_ACTION_SET_AUTO : SANE_ACTION_SET_VALUE;
    const auto status = sane_control_option(m_handle, change.index, action,
                                            buffer.empty() ? nullptr : buffer.data(), &flags);
    if (flags & SANE_INFO_RELOAD_PARAMS)
        ++m_parameterRevision;
    auto response = options();
    const auto refreshError = response.error;
    const auto refreshStatus = response.saneStatus;
    if (status != SANE_STATUS_GOOD) {
        response.error = backendError(status, status == SANE_STATUS_INVAL ? Error::InvalidValue
                                                                        : Error::BackendError).error;
    }
    response.saneStatus = status;
    QJsonObject mutation{{"index"_L1, change.index}, {"flags"_L1, flags},
                         {"inexact"_L1, bool(flags & SANE_INFO_INEXACT)},
                         {"reload-options"_L1, bool(flags & SANE_INFO_RELOAD_OPTIONS)},
                         {"reload-params"_L1, bool(flags & SANE_INFO_RELOAD_PARAMS)}};
    if (refreshError != Error::None) {
        mutation.insert("refresh-error"_L1, static_cast<int>(refreshError));
        if (refreshStatus)
            mutation.insert("refresh-sane-status"_L1, *refreshStatus);
    }
    if (!buffer.empty()) {
        mutation.insert("requested"_L1, change.value);
        if (status == SANE_STATUS_GOOD)
            mutation.insert("returned"_L1, fromBuffer(d, buffer));
    }
    if (!name.isEmpty() && response.data.contains("options"_L1)) {
        QJsonValue accepted(QJsonValue::Undefined);
        int matches = 0;
        const auto records = response.data.value("options"_L1).toArray();
        for (const auto &entry : records) {
            const auto option = entry.toObject();
            if (option.value("name"_L1).toString() == name
                && option.value("type-code"_L1).toInt(-1) == static_cast<int>(d.type)) {
                ++matches;
                accepted = option.value("value"_L1);
            }
        }
        if (matches == 1)
            mutation.insert("accepted"_L1, accepted);
    }
    response.data.insert("change"_L1, mutation);
    return response;
}

} // namespace NanoScanStudio
