// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <QWidget>

class QLabel;
class QStackedWidget;
class QToolButton;

namespace NanoScanStudio {

class ImageCanvas;

class ScanView final : public QWidget
{
    Q_OBJECT

public:
    enum class Kind { Preview, Result };

    explicit ScanView(Kind kind, QWidget *parent = nullptr);
    const Capture::PageRef &page() const;
    void setPage(Capture::PageRef page);

private:
    QWidget *createToolbar(Kind kind);
    ImageCanvas *m_image = nullptr;
    QStackedWidget *m_content = nullptr;
    QList<QToolButton *> m_zoomButtons;
    QLabel *m_metadata = nullptr;
};

} // namespace NanoScanStudio
