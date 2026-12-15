// SPDX-License-Identifier: GPL-3.0-or-later
#include "scanprofile.h"

#include "deviceprotocol.h"
#include "scangeometry.h"

#include <QJsonArray>
#include <QSettings>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace NanoScanStudio::ScanProfiles {
namespace {

using namespace Qt::StringLiterals;

constexpr auto ProfilesKey = "ScanProfiles/profiles-v1"_L1;

bool numeric(const QString &type)
{
    return type == "int"_L1 || type == "fixed"_L1;
}

double wordScale(const QString &type)
{
    return type == "fixed"_L1 ? 65536.0 : 1.0;
}

int priority(const QString &name)
{
    if (name == "source"_L1)
        return 0;
    if (name == "mode"_L1)
        return 1;
    if (name == "depth"_L1)
        return 2;
    if (name == "resolution-bind"_L1)
        return 3;
    if (name == "resolution"_L1 || name == "x-resolution"_L1 || name == "y-resolution"_L1)
        return 4;
    if (name == "paper-size"_L1 || name == "page-size"_L1)
        return 5;
    if (name == "page-width"_L1 || name == "page-height"_L1)
        return 6;
    if (name == "tl-x"_L1 || name == "tl-y"_L1 || name == "br-x"_L1 || name == "br-y"_L1)
        return 8;
    return 7;
}

QVariantMap exportValues(const SavePreferences &exportSettings)
{
    const auto &options = exportSettings.options;
    return {{u"folder"_s, exportSettings.folder}, {u"format"_s, int(options.format)},
            {u"depth"_s, int(options.depth)}, {u"pngCompression"_s, options.pngCompression},
            {u"tiffCompressed"_s, options.tiffCompressed}, {u"jpegQuality"_s, options.jpegQuality},
            {u"keepProfile"_s, options.keepProfile}, {u"pdf"_s, exportSettings.pdf}, {u"pdfJpeg"_s, exportSettings.pdfJpeg}};
}

SavePreferences exportFrom(const QVariantMap &values)
{
    SavePreferences result;
    result.folder = values.value(u"folder"_s).toString();
    auto &options = result.options;
    const auto format = values.value(u"format"_s, int(options.format)).toInt();
    if (format >= int(ImageExport::Format::Png) && format <= int(ImageExport::Format::Jpeg))
        options.format = static_cast<ImageExport::Format>(format);
    if (values.value(u"depth"_s).toInt() == int(ImageExport::Depth::EightBit))
        options.depth = ImageExport::Depth::EightBit;
    options.pngCompression = qBound(0, values.value(u"pngCompression"_s, options.pngCompression).toInt(), 9);
    options.tiffCompressed = values.value(u"tiffCompressed"_s, options.tiffCompressed).toBool();
    options.jpegQuality = qBound(1, values.value(u"jpegQuality"_s, options.jpegQuality).toInt(), 100);
    options.keepProfile = values.value(u"keepProfile"_s, options.keepProfile).toBool();
    result.pdf = values.value(u"pdf"_s).toBool();
    result.pdfJpeg = values.value(u"pdfJpeg"_s).toBool();
    return result;
}

bool validWord(const QJsonValue &value, const QJsonObject &constraint)
{
    const auto number = value.toInteger(std::numeric_limits<qint64>::min());
    if (number < std::numeric_limits<qint32>::min() || number > std::numeric_limits<qint32>::max())
        return false;
    const auto kind = constraint.value("kind"_L1).toString();
    if (kind == "words"_L1)
        return constraint.value("values"_L1).toArray().contains(value);
    if (kind == "range"_L1) {
        const auto min = constraint.value("min"_L1).toInteger();
        const auto max = constraint.value("max"_L1).toInteger();
        const auto quant = constraint.value("quant"_L1).toInteger();
        return number >= min && number <= max && (quant <= 0 || (number - min) % quant == 0);
    }
    return true;
}

} // namespace

QList<ScanProfile> load()
{
    const auto items = QSettings().value(ProfilesKey).toList();
    QList<ScanProfile> result;
    QSet<QString> ids;
    for (const auto &item : items) {
        const auto record = item.toMap();
        ScanProfile profile;
        profile.id = record.value(u"id"_s).toString();
        profile.name = record.value(u"name"_s).toString().trimmed();
        if (profile.id.isEmpty() || profile.name.isEmpty() || ids.contains(profile.id))
            continue;
        ids.insert(profile.id);
        for (const auto &entry : record.value(u"options"_s).toList()) {
            const auto option = QJsonObject::fromVariantMap(entry.toMap());
            if (!option.value("name"_L1).toString().isEmpty() && Device::validUploadValue(option.value("value"_L1)))
                profile.scannerOptions.append(option);
        }
        const auto preview = record.value(u"preview"_s).toMap();
        for (auto it = preview.cbegin(); it != preview.cend(); ++it) {
            const auto dpi = it.value().toDouble();
            if (std::isfinite(dpi) && dpi > 0)
                profile.previewResolutions.insert(it.key(), dpi);
        }
        profile.selection = record.value(u"selection"_s).toRectF();
        profile.marginEnabled = record.value(u"marginEnabled"_s, true).toBool();
        profile.margin = record.value(u"margin"_s, 1).toDouble();
        profile.output = exportFrom(record.value(u"export"_s).toMap());
        const int passes = record.value(u"scanPasses"_s, 1).toInt();
        profile.scanPasses = passes == 3 || passes == 5 ? passes : 1;
        result.append(std::move(profile));
    }
    return result;
}

void save(const QList<ScanProfile> &profiles)
{
    QVariantList records;
    for (const auto &profile : profiles) {
        QVariantList options;
        for (const auto &entry : profile.scannerOptions)
            options.append(entry.toVariantMap());
        QVariantMap preview;
        for (auto it = profile.previewResolutions.cbegin(); it != profile.previewResolutions.cend(); ++it)
            preview.insert(it.key(), it.value());
        records.append(QVariantMap{{u"id"_s, profile.id}, {u"name"_s, profile.name}, {u"options"_s, options},
            {u"preview"_s, preview}, {u"selection"_s, profile.selection}, {u"marginEnabled"_s, profile.marginEnabled},
            {u"margin"_s, profile.margin}, {u"export"_s, exportValues(profile.output)},
            {u"scanPasses"_s, profile.scanPasses}});
    }
    QSettings().setValue(ProfilesKey, records);
}

QList<QJsonObject> scannerOptions(const QJsonObject &snapshot)
{
    QList<QJsonObject> result;
    QHash<QString, int> counts;
    const auto options = snapshot.value("options"_L1).toArray();
    for (const auto &entry : options)
        ++counts[entry.toObject().value("name"_L1).toString()];
    for (const auto &entry : options) {
        const auto option = entry.toObject();
        const auto name = option.value("name"_L1).toString();
        const auto value = option.value("value"_L1);
        // Keep read-only acquisition settings for verification, and
        // persist only actionable advanced values supplied by the backend.
        if (name.isEmpty() || counts.value(name) != 1 || name == "preview"_L1
            || !option.value("active"_L1).toBool() || !option.value("readable"_L1).toBool()
            || value.isNull() || !Device::validUploadValue(value)
            || (priority(name) == 7 && !option.value("writable"_L1).toBool()))
            continue;
        result.append(QJsonObject{{"name"_L1, name}, {"title"_L1, option.value("title"_L1)},
                                  {"type"_L1, option.value("type"_L1)}, {"unit"_L1, option.value("unit"_L1)},
                                  {"value"_L1, value}});
    }
    std::ranges::stable_sort(result, {}, [](const auto &option) {
        return priority(option.value("name"_L1).toString());
    });
    return result;
}

QJsonValue requestedValue(const QJsonObject &saved, const QJsonObject &current)
{
    if (current.isEmpty() || !current.value("active"_L1).toBool()
        || saved.value("unit"_L1) != current.value("unit"_L1))
        return QJsonValue::Undefined;
    const auto original = saved.value("value"_L1);
    const auto from = saved.value("type"_L1).toString();
    const auto to = current.value("type"_L1).toString();
    if (from == to)
        return original;
    if (numeric(from) && numeric(to) && original.isDouble()) {
        const double word = original.toDouble() * wordScale(to) / wordScale(from);
        if (word == std::trunc(word) && word >= std::numeric_limits<qint32>::min() && word <= std::numeric_limits<qint32>::max())
            return int(word);
    }
    return QJsonValue::Undefined;
}

bool accepts(const QJsonObject &current, const QJsonValue &requested)
{
    if (!current.value("writable"_L1).toBool() || !current.value("readable"_L1).toBool()
        || !Device::validUploadValue(requested) || requested.isNull())
        return false;
    const auto constraint = current.value("constraint"_L1).toObject();
    const auto size = current.value("size"_L1).toInt();
    const auto type = current.value("type"_L1).toString();
    if (type == "string"_L1)
        return requested.isString() && !requested.toString().contains(QChar::Null)
            && requested.toString().toLatin1().size() < size
            && (constraint.value("kind"_L1).toString() != "strings"_L1
                || constraint.value("values"_L1).toArray().contains(requested));
    if (type == "bool"_L1)
        return requested.isBool();
    if (!numeric(type))
        return false;
    if (size == 4)
        return validWord(requested, constraint);
    const auto array = requested.toArray();
    return requested.isArray() && size > 4 && array.size() * 4 == size
        && std::ranges::all_of(array, [&](const auto &entry) { return validWord(entry, constraint); });
}

bool isEdge(const QJsonObject &option)
{
    return priority(option.value("name"_L1).toString()) == 8;
}

void orderEdges(QList<QJsonObject> &pending, qsizetype start, const QJsonObject &snapshot)
{
    // Widen the backend window before moving any edge inward.
    const auto expansion = [&](const QJsonObject &saved) {
        const auto name = saved.value("name"_L1).toString();
        const auto current = ScanGeometry::option(snapshot, QLatin1StringView(name.toLatin1()));
        const auto desired = requestedValue(saved, current);
        const auto actual = current.value("value"_L1);
        if (!desired.isDouble() || !actual.isDouble())
            return false;
        return name.startsWith("tl-"_L1) ? desired.toDouble() < actual.toDouble() : desired.toDouble() > actual.toDouble();
    };
    std::stable_partition(pending.begin() + start, pending.end(), expansion);
}

} // namespace NanoScanStudio::ScanProfiles
