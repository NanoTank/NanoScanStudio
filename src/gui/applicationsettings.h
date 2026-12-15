// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "externalapps.h"

#include <QDialog>
#include <QHash>
#include <QJsonObject>

class QComboBox;
class QPushButton;

namespace NanoScanStudio {

class ApplicationSettings final : public QDialog
{
    Q_OBJECT

public:
    ApplicationSettings(const QJsonObject &scannerOptions, const QHash<QString, double> &previewPreferences,
                        QWidget *parent = nullptr);

signals:
    void targetChanged();
    void previewResolutionChanged(const QString &name, double dpi);

private:
    void setTarget(const ExternalApps::Target &target);
    void showTarget(const ExternalApps::Target &target);

    QList<ExternalApps::Application> m_installed;
    QComboBox *m_target;
    QPushButton *m_remove;
};

} // namespace NanoScanStudio
