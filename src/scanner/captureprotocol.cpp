// SPDX-License-Identifier: GPL-3.0-or-later
#include "captureprotocol.h"

#include "controlprotocol.h"

#include <QJsonArray>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace NanoScanStudio::Capture {
namespace {

using namespace Qt::StringLiterals;

constexpr int MaxInt = std::numeric_limits<int>::max();

bool singleFrame(Format format)
{
    return format == Format::Gray || format == Format::Rgb;
}

std::optional<double> decodeNumber(const QJsonValue &value, bool positive)
{
    const auto number = value.toDouble(std::numeric_limits<double>::quiet_NaN());
    if (!std::isfinite(number) || number < std::numeric_limits<int>::min() || number > MaxInt
        || (positive && number <= 0))
        return std::nullopt;
    return number;
}

std::optional<Geometry> decodeGeometry(const QJsonObject &object)
{
    Geometry result;
    const auto x = object.value("x-dpi"_L1);
    const auto y = object.value("y-dpi"_L1);
    const auto edges = object.value("edges"_L1).toArray();
    if (object.size() != 3 || edges.size() != result.edges.size())
        return std::nullopt;
    result.xDpi = decodeNumber(x, true);
    result.yDpi = decodeNumber(y, true);
    if ((!x.isNull() && !result.xDpi) || (!y.isNull() && !result.yDpi))
        return std::nullopt;
    for (qsizetype i = 0; i < edges.size(); ++i) {
        if (edges.at(i).isNull())
            continue;
        const auto edge = edges.at(i).toObject();
        const int unit = edge.value("unit"_L1).toInt(-1);
        const auto value = decodeNumber(edge.value("value"_L1), false);
        if (edge.size() != 2 || !value || unit < 0 || unit > int(Unit::Pixels))
            return std::nullopt;
        result.edges[i] = Coordinate{static_cast<Unit>(unit), *value};
    }
    return result;
}

QJsonValue numberOrNull(std::optional<double> value)
{
    return value ? QJsonValue(*value) : QJsonValue();
}

QJsonObject encodeGeometry(const Geometry &geometry)
{
    QJsonArray edges;
    for (const auto &edge : geometry.edges) {
        if (edge)
            edges.append(QJsonObject{{"unit"_L1, int(edge->unit)}, {"value"_L1, edge->value}});
        else
            edges.append(QJsonValue());
    }
    return {{"x-dpi"_L1, numberOrNull(geometry.xDpi)}, {"y-dpi"_L1, numberOrNull(geometry.yDpi)}, {"edges"_L1, edges}};
}

std::optional<RasterEstimate> decodeEstimate(const QJsonValue &value)
{
    const auto estimate = value.toObject();
    const int width = estimate.value("width"_L1).toInt();
    const int height = estimate.value("height"_L1).toInt();
    if (estimate.size() != 2 || width <= 0 || (height <= 0 && height != -1))
        return {};
    return RasterEstimate{width, height};
}

} // namespace

qint64 Frame::sampleBytesPerRow() const
{
    const qint64 pixels = width;
    const int channels = format == Format::Rgb ? 3 : 1;
    return channels * (depth == 1 ? (pixels + 7) / 8 : pixels * (depth / 8));
}

ByteOrder byteOrder(int depth)
{
    if (depth != 16)
        return ByteOrder::Unspecified;
    return std::endian::native == std::endian::little ? ByteOrder::LittleEndian : ByteOrder::BigEndian;
}

Problem checkFrame(const Image &image, const Frame &frame)
{
    constexpr Problem invalid{Error::InvalidData, Stage::Parameters, {}};
    if (frame.format < Format::Gray || frame.format > Format::Blue || frame.width <= 0
        || (frame.depth != 1 && frame.depth != 8 && frame.depth != 16)
        || (frame.declaredHeight != -1 && frame.declaredHeight <= 0)
        || frame.stride < frame.sampleBytesPerRow())
        return invalid;

    const auto count = image.frames.size();
    if (count >= 3 || frame.last != (singleFrame(frame.format) || count == 2))
        return invalid;
    if (count > 0) {
        const auto &first = image.frames.front();
        if (singleFrame(frame.format) || image.frames.back().last
            || frame.width != first.width || frame.depth != first.depth
            || (frame.declaredHeight != -1 && frame.declaredHeight != first.height())
            || std::ranges::any_of(image.frames, [&](const auto &prior) { return prior.format == frame.format; }))
            return invalid;
    }

    const qint64 expectedHeight = frame.declaredHeight != -1 ? frame.declaredHeight
        : count > 0 ? image.frames.front().height() : 1;
    if (expectedHeight > (MaxImageBytes - image.bytes) / frame.stride)
        return {Error::ResourceLimit, Stage::Parameters, {}};
    return {};
}

bool completeFrame(const Frame &frame)
{
    return frame.bytes > 0 && frame.bytes % frame.stride == 0 && frame.height() <= MaxInt
        && (frame.declaredHeight == -1 || frame.height() == frame.declaredHeight);
}

QJsonObject encodeTarget(const Target &target)
{
    return {{"instance"_L1, target.instance}, {"job"_L1, target.job}, {"image"_L1, target.image}};
}

std::optional<Target> decodeTarget(const QJsonObject &object)
{
    Target target{object.value("instance"_L1).toString(), object.value("job"_L1).toString(),
                  object.value("image"_L1).toString()};
    if (object.size() != 3 || !Control::validIdentifier(target.instance)
        || !Control::validIdentifier(target.job) || !Control::validIdentifier(target.image))
        return std::nullopt;
    return target;
}

QJsonObject encodeProgress(const Progress &progress)
{
    return {{"bytes"_L1, progress.bytes}, {"total"_L1, progress.total ? QJsonValue(*progress.total) : QJsonValue()}};
}

std::optional<Progress> decodeProgress(const QJsonObject &object)
{
    const auto bytes = object.value("bytes"_L1).toInteger(-1);
    const auto total = object.value("total"_L1);
    if (object.size() != 2 || bytes <= 0 || bytes > MaxImageBytes)
        return std::nullopt;
    if (total.isNull())
        return Progress{bytes, {}};
    const auto length = total.toInteger(-1);
    if (length < bytes || length > MaxImageBytes)
        return std::nullopt;
    return Progress{bytes, length};
}

QJsonObject encodeProblem(const Problem &problem)
{
    return {{"error"_L1, int(problem.error)}, {"stage"_L1, int(problem.stage)},
            {"sane-status"_L1, problem.saneStatus ? QJsonValue(*problem.saneStatus) : QJsonValue()}};
}

std::optional<Problem> decodeProblem(const QJsonObject &object)
{
    const int error = object.value("error"_L1).toInt(-1);
    const int stage = object.value("stage"_L1).toInt(-1);
    const auto status = object.value("sane-status"_L1);
    const int code = status.toInt(-1);
    if (object.size() != 3 || error < int(Error::NoDevice) || error > int(Error::ShortWrite)
        || stage < int(Stage::Prepare) || stage > int(Stage::Finalize)
        || (!status.isNull() && (code < 1 || code > 11))
        || (error == int(Error::Backend)) != !status.isNull())
        return std::nullopt;
    return Problem{static_cast<Error>(error), static_cast<Stage>(stage),
                   status.isNull() ? std::optional<int>() : code};
}

bool requiresReconnect(const Problem &problem)
{
    // SANE_STATUS_IO_ERROR can indicate a lost device. Reopen to establish readiness.
    constexpr int SaneIoError = 9;
    return problem.error == Error::Backend && problem.saneStatus == SaneIoError;
}

QJsonObject encodeImage(const Image &image)
{
    QJsonArray frames;
    for (const auto &frame : image.frames) {
        frames.append(QJsonObject{{"format"_L1, int(frame.format)}, {"width"_L1, frame.width},
                                  {"depth"_L1, frame.depth}, {"stride"_L1, frame.stride},
                                  {"declared-height"_L1, frame.declaredHeight}, {"last"_L1, frame.last},
                                  {"bytes"_L1, frame.bytes}});
    }
    QJsonObject result{{"byte-order"_L1, int(image.byteOrder)}, {"bytes"_L1, image.bytes},
                       {"geometry"_L1, encodeGeometry(image.geometry)}, {"frames"_L1, frames}};
    if (image.estimate)
        result.insert("estimate"_L1, QJsonObject{{"width"_L1, image.estimate->width}, {"height"_L1, image.estimate->height}});
    if (image.startedGeometry)
        result.insert("started-geometry"_L1, encodeGeometry(*image.startedGeometry));
    return result;
}

std::optional<Image> decodeImage(const QJsonObject &object)
{
    const auto frames = object.value("frames"_L1).toArray();
    const auto geometry = decodeGeometry(object.value("geometry"_L1).toObject());
    const int order = object.value("byte-order"_L1).toInt(-1);
    const bool hasEstimate = object.contains("estimate"_L1);
    const bool hasStarted = object.contains("started-geometry"_L1);
    if (object.size() != 4 + hasEstimate + hasStarted || frames.isEmpty() || frames.size() > 3 || !geometry)
        return std::nullopt;
    Image image{static_cast<ByteOrder>(order), *geometry, {}};
    if (hasEstimate && !(image.estimate = decodeEstimate(object.value("estimate"_L1))))
        return std::nullopt;
    if (hasStarted && !(image.startedGeometry = decodeGeometry(object.value("started-geometry"_L1).toObject())))
        return std::nullopt;
    for (const auto &entry : frames) {
        const auto item = entry.toObject();
        const auto last = item.value("last"_L1);
        const Frame frame{static_cast<Format>(item.value("format"_L1).toInt(-1)),
                          item.value("width"_L1).toInt(), item.value("depth"_L1).toInt(),
                          item.value("stride"_L1).toInt(), item.value("declared-height"_L1).toInt(),
                          last.toBool(), item.value("bytes"_L1).toInteger(-1)};
        if (item.size() != 7 || !last.isBool() || checkFrame(image, frame).error != Error::None
            || frame.bytes > MaxImageBytes - image.bytes || !completeFrame(frame)
            || (!image.frames.empty() && frame.height() != image.frames.front().height())
            || image.byteOrder != byteOrder(frame.depth))
            return std::nullopt;
        image.bytes += frame.bytes;
        image.frames.push_back(frame);
    }
    if (!image.frames.back().last || image.bytes != object.value("bytes"_L1).toInteger(-1))
        return std::nullopt;
    return image;
}

} // namespace NanoScanStudio::Capture
