// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>

class QLabel;
class QListWidget;
class QPushButton;

namespace NanoScanStudio {

class ScannerSession;

class ScannerDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit ScannerDialog(ScannerSession &session, QWidget *parent = nullptr);

private:
    void rebuildLists();
    void updateActions();

    ScannerSession &m_session;
    QListWidget *m_found;
    QListWidget *m_known;
    QLabel *m_status;
    QPushButton *m_search;
    QPushButton *m_add;
    QPushButton *m_select;
    QPushButton *m_rename;
    QPushButton *m_remove;
    QPushButton *m_reconnect;
    bool m_searched = false;
};

} // namespace NanoScanStudio
