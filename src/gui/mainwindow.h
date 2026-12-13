// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QMainWindow>

class QSplitter;
class QToolButton;

namespace NanoScanStudio {

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QWidget *createDeviceBar();
    QWidget *createSettingsPanel();
    QWidget *createScanBar();

    QSplitter *m_workspace = nullptr;
    QToolButton *m_advanced = nullptr;
};

} // namespace NanoScanStudio
