// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QJsonObject>

class QFormLayout;
class QComboBox;
class QWidget;

namespace NanoScanStudio {

class ScannerSession;

class ScannerOptions final : public QObject
{
    Q_OBJECT

public:
    ScannerOptions(ScannerSession &session, QFormLayout *basic, QWidget *advanced, QWidget *geometrySettings,
                   QObject *parent);
    void setAdvancedVisible(bool visible);

private:
    void rebuild();
    void rebuildAdvanced();
    void updateAvailability();
    QWidget *editor(const QJsonObject &option, const QString &label);
    void openArrayEditor(QWidget *owner, const QJsonObject &option, int generation, const QString &session);
    void addBasic(const QString &label, QWidget *field);
    QString unitText(const QJsonObject &option) const;
    QString constraintText(const QJsonObject &option) const;
    QString valueText(const QJsonObject &option, const QJsonValue &value) const;

    ScannerSession &m_session;
    QFormLayout *m_basic;
    QWidget *m_advanced;
    QWidget *m_geometrySettings;
    QWidget *m_advancedContents = nullptr;
    QComboBox *m_passes = nullptr;
    int m_firstRow;
    int m_basicRows = 0;
    bool m_expanded = false;
};

} // namespace NanoScanStudio
