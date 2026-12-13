// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QJsonObject>
#include <QMetaType>

#include <array>
#include <optional>
#include <vector>

namespace NanoScanStudio::Capture {

inline constexpr int BlockBytes = 256 * 1024;
inline constexpr qint64 MaxImageBytes = 64LL * 1024 * 1024 * 1024;
inline constexpr qint64 StorageReserve = 64LL * 1024 * 1024;

enum class Format { Gray, Rgb, Red, Green, Blue };
enum class ByteOrder { Unspecified, LittleEndian, BigEndian };
enum class Unit { Millimeters, Pixels };
enum class Error { None, NoDevice, Backend, InvalidData, ResourceLimit, Storage, NoSpace, Quota,
                   ShortWrite, Interrupted, Timeout, Cancelled };
enum class Stage { Prepare, Start, Parameters, Read, Write, Finalize, Validate };

struct Problem
{
    Error error = Error::None;
    Stage stage = Stage::Prepare;
    std::optional<int> saneStatus;
};

struct Target
{
    QString instance;
    QString job;
    QString image;
    bool operator==(const Target &) const = default;
};

struct Progress
{
    qint64 bytes;
    std::optional<qint64> total;
};

struct Coordinate
{
    Unit unit;
    double value;
    bool operator==(const Coordinate &) const = default;
};

struct Geometry
{
    std::optional<double> xDpi;
    std::optional<double> yDpi;
    // Left, top, right, bottom.
    std::array<std::optional<Coordinate>, 4> edges;
    bool operator==(const Geometry &) const = default;
};

struct RasterEstimate
{
    int width;
    int height; // -1 when the backend cannot estimate the height.
};

struct Frame
{
    Format format;
    int width;
    int depth;
    int stride;
    int declaredHeight;
    bool last;
    qint64 bytes = 0;

    qint64 sampleBytesPerRow() const;
    qint64 height() const { return bytes / stride; } // For validated frames.
};

struct Image
{
    ByteOrder byteOrder;
    Geometry geometry;
    std::vector<Frame> frames;
    qint64 bytes = 0;
    std::optional<RasterEstimate> estimate = {};
    std::optional<Geometry> startedGeometry = {};
};

ByteOrder byteOrder(int depth);
// Validate incoming parameters against the preceding, fully read frames.
Problem checkFrame(const Image &image, const Frame &frame);
bool completeFrame(const Frame &frame);

QJsonObject encodeTarget(const Target &target);
std::optional<Target> decodeTarget(const QJsonObject &object);
QJsonObject encodeProgress(const Progress &progress);
std::optional<Progress> decodeProgress(const QJsonObject &object);
QJsonObject encodeProblem(const Problem &problem);
std::optional<Problem> decodeProblem(const QJsonObject &object);
bool requiresReconnect(const Problem &problem);
QJsonObject encodeImage(const Image &image);
std::optional<Image> decodeImage(const QJsonObject &object);

} // namespace NanoScanStudio::Capture

Q_DECLARE_METATYPE(NanoScanStudio::Capture::Progress)
Q_DECLARE_METATYPE(NanoScanStudio::Capture::Problem)
