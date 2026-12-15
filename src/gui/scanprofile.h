// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "savedialog.h"

#include <QHash>
#include <QJsonObject>
#include <QRectF>

namespace NanoScanStudio {

struct ScanProfile
{
    QString id;
    QString name;
    QList<QJsonObject> scannerOptions;
    QHash<QString, double> previewResolutions;
    QRectF selection;
    bool marginEnabled = true;
    double margin = 1;
    SavePreferences output;
    int scanPasses = 1;
};

namespace ScanProfiles {

QList<ScanProfile> load();
void save(const QList<ScanProfile> &profiles);
QList<QJsonObject> scannerOptions(const QJsonObject &snapshot);
QJsonValue requestedValue(const QJsonObject &saved, const QJsonObject &current);
bool accepts(const QJsonObject &current, const QJsonValue &requested);
void orderEdges(QList<QJsonObject> &pending, qsizetype start, const QJsonObject &snapshot);
bool isEdge(const QJsonObject &option);

} // namespace ScanProfiles
} // namespace NanoScanStudio
