// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "captureprotocol.h"

#include <QRectF>
#include <QSet>

namespace NanoScanStudio::ScanGeometry {

inline constexpr double Epsilon = 1e-8;
inline constexpr std::array EdgeNames{"tl-x", "tl-y", "br-x", "br-y"};
inline constexpr std::array ResolutionNames{"resolution", "x-resolution", "y-resolution"};

struct WordOption
{
    QJsonObject descriptor;
    bool valid() const;
    bool writable() const;
    qint64 value() const;
    double scale() const;
    QString unit() const;
    // Direction -1 rounds down, +1 rounds up, 0 finds the nearest. Results
    // are clamped to the reachable domain, including the last quantized step.
    qint64 snap(double word, int direction = 0) const;
    std::optional<std::pair<qint64, qint64>> limits() const;
};

QJsonObject option(const QJsonObject &snapshot, QLatin1StringView name);
qint64 resolutionWord(const WordOption &control, double dpi);
QList<WordOption> resolutionControls(const QJsonObject &snapshot);
Capture::Geometry reported(const QJsonObject &snapshot);
QRectF millimeters(const Capture::Geometry &geometry);
struct RasterMapping
{
    QRectF area;
    bool approximate = false;
};
RasterMapping mapRaster(const Capture::Image &image);
bool geometryChangedDuringCapture(const Capture::Image &image);
QRectF bounds(const QJsonObject &snapshot);
QRectF expanded(QRectF selection, double margin);
bool covers(QRectF outer, QRectF inner);
bool flatbed(const QJsonObject &snapshot);
bool isFlatbedSource(QStringView value);
bool sameCoordinateContext(const QJsonObject &before, const QJsonObject &after);
bool sameOption(const QJsonObject &before, const QJsonObject &after);
bool equivalentValue(const QJsonObject &before, const QJsonObject &after);

struct EdgeChange
{
    WordOption option;
    qint64 target;
};
std::optional<EdgeChange> nextEdge(const QJsonObject &snapshot, QRectF area, const QSet<QString> &blocked = {});

} // namespace NanoScanStudio::ScanGeometry
