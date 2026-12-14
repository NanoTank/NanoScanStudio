// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"

#include <QWidget>

#include <array>

class QAction;
class QDoubleSpinBox;
class QHBoxLayout;
class QLabel;
class QStackedWidget;
class QToolButton;

namespace NanoScanStudio {

class ImageCanvas;
class ImageDiagnostics;

class ScanView final : public QWidget
{
    Q_OBJECT

public:
    enum class Kind { Preview, Result };

    explicit ScanView(Kind kind, QWidget *parent = nullptr);
    const Capture::PageRef &page() const;
    void setPage(Capture::PageRef page, bool keepStaleSelection = false, int clockwiseTurns = 0);
    void addDocumentPanel(QWidget *panel);
    void setDocumentPanelChecked(bool checked);
    void setDocumentPanelEnabled(bool enabled);
    void setProfileEditable(bool editable);
    bool assignScannerProfile(QByteArray profile);
    void setAreaContext(QRectF bounds, bool changed);
    void setAreaEditable(bool editable, bool canClear = true);
    void setSafetyMargin(double margin);
    bool restoreProfileArea(QRectF area);
    bool hasUnmappedPreview() const { return page() && m_previewCurrent && !m_raster.isValid(); }
    QRectF selection() const { return m_selection; }
    bool selectionCurrent() const { return !m_selection.isValid() || m_selectionCurrent; }

signals:
    void areaChanged();
    void scannerProfileRequested();
    void documentPanelToggled(bool visible);

private slots:
    void clearSelection();

private:
    QWidget *createAreaFields();
    void updateArea();
    QRectF selectionBounds() const;
    void setSelection(QRectF selection);
    void editField(size_t field, double value);
    QWidget *createToolbar(Kind kind);
    ImageCanvas *m_image = nullptr;
    ImageDiagnostics *m_diagnostics = nullptr;
    QAction *m_diagnosticsAction = nullptr;
    QAction *m_scannerProfile = nullptr;
    QAction *m_documentPanel = nullptr;
    QHBoxLayout *m_imageRow = nullptr;
    Capture::PageRef m_profiledPage;
    QStackedWidget *m_content = nullptr;
    QList<QToolButton *> m_zoomButtons;
    QLabel *m_metadata = nullptr;
    QLabel *m_areaNotice = nullptr;
    QAction *m_pan = nullptr;
    QAction *m_clear = nullptr;
    std::array<QDoubleSpinBox *, 4> m_fields{};
    QRectF m_bounds;
    QRectF m_raster;
    QRectF m_previewAccepted;
    QRectF m_selection;
    double m_margin = 1;
    bool m_previewCurrent = false;
    bool m_previewApproximate = false;
    bool m_canClear = false;
    bool m_selectionCurrent = true;
    bool m_areaEditable = false;
};

} // namespace NanoScanStudio
