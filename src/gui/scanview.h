// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <QWidget>

class QLabel;

namespace NanoScanStudio {

class ScanView final : public QWidget
{
    Q_OBJECT

public:
    enum class Kind { Preview, Result };

    explicit ScanView(Kind kind, QWidget *parent = nullptr);
    const Capture::PageRef &page() const { return m_page; }
    void setPage(Capture::PageRef page);

private:
    QWidget *createToolbar(Kind kind);
    Capture::PageRef m_page;
    QLabel *m_emptyMessage = nullptr;
    QLabel *m_metadata = nullptr;
};

} // namespace NanoScanStudio
