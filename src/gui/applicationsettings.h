// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "externalapps.h"

#include <QDialog>

class QComboBox;
class QPushButton;

namespace NanoScanStudio {

class ApplicationSettings final : public QDialog
{
    Q_OBJECT

public:
    explicit ApplicationSettings(QWidget *parent = nullptr);

signals:
    void targetChanged();

private:
    void setTarget(const ExternalApps::Target &target);
    void showTarget(const ExternalApps::Target &target);

    QList<ExternalApps::Application> m_installed;
    QComboBox *m_target;
    QPushButton *m_remove;
};

} // namespace NanoScanStudio
