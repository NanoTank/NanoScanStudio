// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <QWidget>

#include <array>

class QAction;
class QDoubleSpinBox;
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
    void setAreaContext(QRectF bounds, bool changed);
    void setAreaEditable(bool editable);
    void setSafetyMargin(double margin);
    QRectF selection() const { return m_selection; }
    bool selectionCurrent() const { return !m_selection.isValid() || m_selectionCurrent; }

signals:
    void areaChanged();

private slots:
    void clearSelection();

private:
    QWidget *createAreaFields();
    void updateArea();
    void setSelection(QRectF selection);
    void editField(size_t field, double value);
    QWidget *createToolbar(Kind kind);
    ImageCanvas *m_image = nullptr;
    QStackedWidget *m_content = nullptr;
    QList<QToolButton *> m_zoomButtons;
    QLabel *m_metadata = nullptr;
    QLabel *m_areaNotice = nullptr;
    QAction *m_pan = nullptr;
    QAction *m_clear = nullptr;
    std::array<QDoubleSpinBox *, 4> m_fields{};
    QRectF m_bounds;
    QRectF m_raster;
    QRectF m_selection;
    double m_margin = 1;
    bool m_previewCurrent = false;
    bool m_selectionCurrent = true;
    bool m_areaEditable = false;
};

} // namespace NanoScanStudio
