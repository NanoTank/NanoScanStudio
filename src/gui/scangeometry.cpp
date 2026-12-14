// SPDX-License-Identifier: GPL-3.0-or-later
#include "scangeometry.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <limits>

namespace NanoScanStudio::ScanGeometry {
namespace {

using namespace Qt::StringLiterals;

constexpr double MmPerInch = 25.4;
constexpr qint64 MinWord = std::numeric_limits<qint32>::min();
constexpr qint64 MaxWord = std::numeric_limits<qint32>::max();

double mmPerUnit(Capture::Unit unit, const std::optional<double> &dpi)
{
    return unit == Capture::Unit::Millimeters ? 1 : (dpi && *dpi > 0 ? MmPerInch / *dpi : 0);
}

QRectF rectangle(const std::array<double, 4> &edges)
{
    if (!std::ranges::all_of(edges, [](double edge) { return std::isfinite(edge); }))
        return {};
    const QRectF result(QPointF(edges[0], edges[1]), QPointF(edges[2], edges[3]));
    return result.isValid() ? result : QRectF{};
}

std::optional<double> dpi(const QJsonObject &snapshot, const char *name)
{
    const WordOption control{option(snapshot, QLatin1StringView(name))};
    if (control.valid() && control.unit() == "dpi"_L1 && control.value() > 0)
        return control.value() / control.scale();
    return {};
}

} // namespace

QJsonObject option(const QJsonObject &snapshot, QLatin1StringView name)
{
    QJsonObject result;
    for (const auto &entry : snapshot.value("options"_L1).toArray()) {
        const auto candidate = entry.toObject();
        if (candidate.value("name"_L1).toString() != name)
            continue;
        if (!result.isEmpty())
            return {};
        result = candidate;
    }
    return result;
}

bool WordOption::valid() const
{
    const auto type = descriptor.value("type"_L1).toString();
    return descriptor.value("active"_L1).toBool() && descriptor.value("size"_L1).toInt() == 4
        && (type == "int"_L1 || type == "fixed"_L1) && descriptor.value("value"_L1).isDouble();
}

bool WordOption::writable() const { return valid() && descriptor.value("writable"_L1).toBool(); }
qint64 WordOption::value() const { return descriptor.value("value"_L1).toInteger(); }
double WordOption::scale() const { return descriptor.value("type"_L1).toString() == "fixed"_L1 ? 65536 : 1; }
QString WordOption::unit() const { return descriptor.value("unit"_L1).toString(); }

std::optional<std::pair<qint64, qint64>> WordOption::limits() const
{
    if (!valid())
        return {};
    if (!writable())
        return std::pair{value(), value()};
    const auto constraint = descriptor.value("constraint"_L1).toObject();
    const auto kind = constraint.value("kind"_L1).toString();
    if (kind == "range"_L1) {
        const qint64 lo = constraint.value("min"_L1).toInteger();
        const qint64 hi = constraint.value("max"_L1).toInteger();
        const qint64 step = std::max<qint64>(1, constraint.value("quant"_L1).toInteger());
        if (hi >= lo)
            return std::pair{lo, lo + (hi - lo) / step * step};
    } else if (kind == "words"_L1) {
        const auto words = constraint.value("values"_L1).toArray();
        if (!words.isEmpty()) {
            const auto [lo, hi] = std::ranges::minmax_element(words, {}, [](const auto &word) {
                return QJsonValue(word).toInteger();
            });
            return std::pair{QJsonValue(*lo).toInteger(), QJsonValue(*hi).toInteger()};
        }
    }
    return {};
}

qint64 WordOption::snap(double word, int direction) const
{
    if (!writable() || !std::isfinite(word))
        return value();
    const auto constraint = descriptor.value("constraint"_L1).toObject();
    const auto kind = constraint.value("kind"_L1).toString();
    const auto domain = limits();
    if (kind == "words"_L1 && domain) {
        qint64 best = direction < 0 ? domain->first : domain->second;
        double distance = std::numeric_limits<double>::infinity();
        for (const auto &entry : constraint.value("values"_L1).toArray()) {
            const auto candidate = entry.toInteger();
            const auto delta = candidate - word;
            if ((direction < 0 && delta > Epsilon) || (direction > 0 && delta < -Epsilon))
                continue;
            if (std::abs(delta) < distance || (std::abs(delta) == distance && candidate < best)) {
                best = candidate;
                distance = std::abs(delta);
            }
        }
        return best;
    }
    const auto [lo, hi] = domain.value_or(std::pair{MinWord, MaxWord});
    const auto step = std::max<qint64>(1, constraint.value("quant"_L1).toInteger());
    const double position = (std::clamp(word, double(lo), double(hi)) - lo) / step;
    const auto rounded = direction < 0 ? std::floor(position + Epsilon)
        : direction > 0 ? std::ceil(position - Epsilon) : std::round(position);
    return lo + qint64(rounded) * step;
}

qint64 resolutionWord(const WordOption &control, double dpi)
{
    const auto nearest = control.snap(dpi * control.scale());
    return nearest > 0 ? nearest : control.snap(1, 1);
}

QList<WordOption> resolutionControls(const QJsonObject &snapshot)
{
    const bool x = dpi(snapshot, "x-resolution").has_value();
    const bool y = dpi(snapshot, "y-resolution").has_value();
    QList<WordOption> controls;
    for (const auto *name : ResolutionNames) {
        WordOption control{option(snapshot, QLatin1StringView(name))};
        if (control.valid() && control.unit() == "dpi"_L1 && (QLatin1StringView(name) != "resolution"_L1 || !x || !y))
            controls.append(std::move(control));
    }
    return controls;
}

Capture::Geometry reported(const QJsonObject &snapshot)
{
    Capture::Geometry result;
    const auto combined = dpi(snapshot, "resolution");
    result.xDpi = dpi(snapshot, "x-resolution");
    result.yDpi = dpi(snapshot, "y-resolution");
    if (!result.xDpi)
        result.xDpi = combined;
    if (!result.yDpi)
        result.yDpi = combined;
    for (size_t i = 0; i < EdgeNames.size(); ++i) {
        const WordOption edge{option(snapshot, QLatin1StringView(EdgeNames[i]))};
        if (edge.valid() && (edge.unit() == "mm"_L1 || edge.unit() == "pixel"_L1)) {
            result.edges[i] = Capture::Coordinate{
                edge.unit() == "mm"_L1 ? Capture::Unit::Millimeters : Capture::Unit::Pixels,
                edge.value() / edge.scale()};
        }
    }
    return result;
}

QRectF millimeters(const Capture::Geometry &geometry)
{
    std::array<double, 4> edges{};
    for (size_t i = 0; i < edges.size(); ++i) {
        const auto &edge = geometry.edges[i];
        if (!edge || edge->unit != geometry.edges[0]->unit)
            return {};
        const double factor = mmPerUnit(edge->unit, i % 2 ? geometry.yDpi : geometry.xDpi);
        if (!factor)
            return {};
        edges[i] = edge->value * factor;
    }
    return rectangle(edges);
}

bool geometryChangedDuringCapture(const Capture::Image &image)
{
    if (!image.startedGeometry)
        return false;
    const auto &before = image.geometry;
    const auto &after = *image.startedGeometry;
    if ((after.xDpi && before.xDpi != after.xDpi) || (after.yDpi && before.yDpi != after.yDpi))
        return true;
    for (size_t i = 0; i < before.edges.size(); ++i)
        if (after.edges[i] && before.edges[i] != after.edges[i])
            return true;
    return false;
}

RasterMapping mapRaster(const Capture::Image &image)
{
    const auto &geometry = image.geometry;
    const auto area = millimeters(geometry);
    if (!area.isValid() || !geometry.xDpi || !geometry.yDpi || image.frames.empty()
        || geometryChangedDuringCapture(image))
        return {};
    const auto &frame = image.frames.front();
    const double pitchX = MmPerInch / *geometry.xDpi;
    const double pitchY = MmPerInch / *geometry.yDpi;
    const double expectedX = area.width() / pitchX;
    const double expectedY = area.height() / pitchY;
    constexpr double RoundingPixels = 2;
    const bool approximate = std::abs(expectedX - frame.width) > RoundingPixels
        || std::abs(expectedY - frame.height()) > RoundingPixels;
    if (approximate) {
        // With a discrepancy, require independent pre-start size and active
        // option read-back. Pixel units may use a different backend grid.
        if (geometry.edges[0]->unit != Capture::Unit::Millimeters || image.startedGeometry != image.geometry
            || !image.estimate || image.estimate->height <= 0)
            return {};

        const auto [width, height] = *image.estimate;
        const auto supportsShorterRaster = [](double expected, qint64 estimated, qint64 delivered) {
            return estimated <= expected + RoundingPixels && delivered <= expected + RoundingPixels
                && delivered <= estimated + RoundingPixels;
        };
        // Some backends align scan-line widths after estimating the unaligned
        // raster. An extension counts only when the estimate matches the
        // geometry and the active width is the next small binary block.
        const auto alignedWidth = [&] {
            if (frame.width <= expectedX + RoundingPixels || std::abs(width - expectedX) > RoundingPixels)
                return false;
            for (int block = 4; block <= 64 && width >= 2 * block; block *= 2)
                if (frame.width > width && frame.width % block == 0 && frame.width - width < block)
                    return true;
            return false;
        };
        const bool validWidth = std::abs(expectedX - frame.width) <= RoundingPixels
            || supportsShorterRaster(expectedX, width, frame.width) || alignedWidth();
        const bool validHeight = std::abs(expectedY - frame.height()) <= RoundingPixels
            || supportsShorterRaster(expectedY, height, frame.height());
        if (!validWidth || !validHeight)
            return {};
    }
    return {QRectF(area.topLeft(), QSizeF(frame.width * pitchX, frame.height() * pitchY)), approximate};
}

QRectF bounds(const QJsonObject &snapshot)
{
    auto geometry = reported(snapshot);
    for (size_t i = 0; i < EdgeNames.size(); ++i) {
        const WordOption edge{option(snapshot, QLatin1StringView(EdgeNames[i]))};
        const auto limits = edge.limits();
        if (!geometry.edges[i] || !limits)
            return {};
        geometry.edges[i]->value = (i < 2 ? limits->first : limits->second) / edge.scale();
    }
    return millimeters(geometry);
}

QRectF expanded(QRectF selection, double margin)
{
    return selection.adjusted(-margin, -margin, margin, margin);
}

bool covers(QRectF outer, QRectF inner)
{
    return outer.isValid() && inner.isValid()
        && outer.adjusted(-Epsilon, -Epsilon, Epsilon, Epsilon).contains(inner);
}

bool flatbed(const QJsonObject &snapshot)
{
    const auto source = option(snapshot, "source"_L1);
    if (source.isEmpty()) {
        // A device without a source selector may have a fixed scan surface.
        for (const auto &entry : snapshot.value("options"_L1).toArray())
            if (entry.toObject().value("name"_L1).toString() == "source"_L1)
                return false;
        return true;
    }
    return isFlatbedSource(source.value("value"_L1).toString());
}

bool isFlatbedSource(QStringView value)
{
    return value.contains("flatbed"_L1, Qt::CaseInsensitive) || value.contains("flat bed"_L1, Qt::CaseInsensitive)
        || value.contains("flat-bed"_L1, Qt::CaseInsensitive) || value.contains("platen"_L1, Qt::CaseInsensitive)
        || value.contains("document table"_L1, Qt::CaseInsensitive);
}

bool sameOption(const QJsonObject &before, const QJsonObject &after)
{
    if (before.isEmpty() || after.isEmpty())
        return false;
    for (const auto key : {"name"_L1, "type"_L1, "unit"_L1, "size"_L1})
        if (before.value(key) != after.value(key))
            return false;
    return true;
}

bool equivalentValue(const QJsonObject &before, const QJsonObject &after)
{
    if (!sameOption(before, after))
        return false;
    if (before.value("value"_L1) == after.value("value"_L1))
        return true;
    const WordOption original{before};
    const WordOption actual{after};
    if (!original.valid() || !actual.writable() || actual.scale() == 1 || actual.unit() == "dpi"_L1)
        return false;
    const auto domain = after.value("constraint"_L1).toObject();
    const auto quantum = domain.value("quant"_L1).toInteger();
    return domain.value("kind"_L1).toString() == "range"_L1 && quantum > 0
        && before.value("constraint"_L1) == after.value("constraint"_L1)
        && std::abs(original.value() - actual.value()) <= quantum / 2
        && actual.snap(original.value()) == actual.snap(actual.value());
}

namespace {

QJsonObject coordinateContext(const QJsonObject &snapshot)
{
    QJsonObject result;
    const auto add = [&](QLatin1StringView name, bool retainConstraint) {
        auto record = option(snapshot, name);
        if (record.isEmpty())
            return;
        QJsonObject field;
        for (const auto key : {"name"_L1, "value"_L1, "type"_L1, "size"_L1, "unit"_L1, "active"_L1, "writable"_L1}) {
            if (record.contains(key))
                field.insert(key, record.value(key));
        }
        if (retainConstraint)
            field.insert("constraint"_L1, record.value("constraint"_L1));
        result.insert(name, field);
    };
    for (const auto name : {"source"_L1, "page-width"_L1, "page-height"_L1,
                            "preview"_L1, "preview-in-gray"_L1, "orientation"_L1,
                            "paper-size"_L1, "rotate"_L1, "rotation"_L1, "deskew"_L1})
        add(name, false);
    bool pixel = false;
    for (const auto *name : EdgeNames) {
        const QLatin1StringView key(name);
        pixel |= option(snapshot, key).value("unit"_L1).toString() == "pixel"_L1;
        add(key, true);
    }
    if (pixel)
        for (const auto *name : ResolutionNames)
            add(QLatin1StringView(name), false);
    return result;
}

} // namespace

bool sameCoordinateContext(const QJsonObject &before, const QJsonObject &after)
{
    const auto left = coordinateContext(before);
    const auto right = coordinateContext(after);
    if (left.keys() != right.keys())
        return false;
    for (const auto &name : left.keys()) {
        auto oldField = left.value(name).toObject();
        auto newField = right.value(name).toObject();
        if (!equivalentValue(oldField, newField))
            return false;
        oldField.remove("value"_L1);
        newField.remove("value"_L1);
        if (oldField != newField)
            return false;
    }
    return true;
}

std::optional<EdgeChange> nextEdge(const QJsonObject &snapshot, QRectF area, const QSet<QString> &blocked)
{
    const auto geometry = reported(snapshot);
    const std::array targets{area.left(), area.top(), area.right(), area.bottom()};
    std::optional<EdgeChange> contraction;
    for (size_t i = 0; i < EdgeNames.size(); ++i) {
        const WordOption edge{option(snapshot, QLatin1StringView(EdgeNames[i]))};
        if (!geometry.edges[i] || !edge.writable() || blocked.contains(QLatin1StringView(EdgeNames[i])))
            continue;
        const double factor = mmPerUnit(geometry.edges[i]->unit, i % 2 ? geometry.yDpi : geometry.xDpi);
        if (!factor)
            continue;
        const auto target = edge.snap(targets[i] * edge.scale() / factor, i < 2 ? -1 : 1);
        if (target == edge.value())
            continue;
        const EdgeChange change{edge, target};
        // Expand first so an existing narrow or disjoint rectangle does not
        // block writes to the opposite edge.
        if (i < 2 ? target < edge.value() : target > edge.value())
            return change;
        if (!contraction)
            contraction = change;
    }
    return contraction;
}

} // namespace NanoScanStudio::ScanGeometry
