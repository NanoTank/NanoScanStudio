// SPDX-License-Identifier: GPL-3.0-or-later
#include "scanview.h"

#include "imagecanvas.h"
#include "imagediagnostics.h"
#include "scangeometry.h"
#include "toolbaricons.h"

#include <QAction>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <utility>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

class EmptyImageIcon final : public QWidget
{
public:
    using QWidget::QWidget;

    QSize sizeHint() const override
    {
        const int side = 4 * fontMetrics().height();
        return {side, side};
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal side = qMin(width(), height());
        painter.translate((width() - side) / 2, (height() - side) / 2);
        painter.scale(side / 64, side / 64);

        auto highlight = palette().color(QPalette::Highlight);
        auto surface = highlight;
        surface.setAlphaF(0.10);
        painter.setPen(Qt::NoPen);
        painter.setBrush(surface);
        painter.drawRoundedRect(QRectF(1, 1, 62, 62), 14, 14);

        QPainterPath guides;
        guides.moveTo(13, 23);
        guides.lineTo(13, 14);
        guides.lineTo(22, 14);
        guides.moveTo(42, 14);
        guides.lineTo(51, 14);
        guides.lineTo(51, 23);
        guides.moveTo(51, 41);
        guides.lineTo(51, 50);
        guides.lineTo(42, 50);
        guides.moveTo(22, 50);
        guides.lineTo(13, 50);
        guides.lineTo(13, 41);
        painter.setPen(QPen(highlight, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(guides);

        QPainterPath sheet;
        sheet.moveTo(23, 19);
        sheet.lineTo(36, 19);
        sheet.lineTo(42, 25);
        sheet.lineTo(42, 45);
        sheet.lineTo(23, 45);
        sheet.closeSubpath();
        sheet.moveTo(36, 19);
        sheet.lineTo(36, 25);
        sheet.lineTo(42, 25);
        painter.setPen(QPen(palette().color(QPalette::Text), 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(sheet);
    }
};

class MillimeterRuler final : public QWidget
{
public:
    MillimeterRuler(ImageCanvas *image, Qt::Orientation orientation, QWidget *parent)
        : QWidget(parent), m_image(image), m_orientation(orientation)
    {
        connect(image, &ImageCanvas::viewChanged, this, QOverload<>::of(&QWidget::update));
        const int thickness = fontMetrics().height() + 10;
        if (orientation == Qt::Horizontal)
            setFixedHeight(thickness);
        else
            setFixedWidth(thickness);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const auto physical = m_image->physicalRaster();
        const auto image = m_image->imageRect();
        if (!physical.isValid() || !image.isValid())
            return;

        const bool horizontal = m_orientation == Qt::Horizontal;
        const double start = horizontal ? physical.left() : physical.top();
        const double length = horizontal ? physical.width() : physical.height();
        const double pixelLength = horizontal ? image.width() : image.height();
        const double scale = pixelLength / length;
        const auto offset = mapFromGlobal(m_image->viewport()->mapToGlobal(QPoint()));
        const double viewportStart = horizontal ? offset.x() : offset.y();
        const double viewportEnd = viewportStart
            + (horizontal ? m_image->viewport()->width() : m_image->viewport()->height());
        const double origin = viewportStart + (horizontal ? image.left() : image.top());
        const double from = std::max(viewportStart, origin);
        const double to = std::min(viewportEnd, origin + pixelLength);
        if (to <= from || !std::isfinite(scale))
            return;

        const double estimate = std::max(64, fontMetrics().horizontalAdvance(u"−000.00"_s) + 10) / scale;
        const double base = std::pow(10.0, std::floor(std::log10(estimate)));
        const double ratio = estimate / base;
        const double major = std::max(0.01, base * (ratio <= 1 ? 1 : ratio <= 2 ? 2 : ratio <= 5 ? 5 : 10));
        const double step = major / 5;
        if (!(step > 0) || !std::isfinite(step))
            return;

        QPainter painter(this);
        painter.setPen(palette().color(QPalette::WindowText));
        if (!horizontal) {
            painter.translate(width(), 0);
            painter.rotate(90);
        }
        const int thickness = horizontal ? height() : width();
        painter.setClipRect(QRectF(from, 0, to - from, thickness));
        painter.drawLine(QPointF(from, thickness - 1), QPointF(to, thickness - 1));
        const double firstIndex = std::ceil((start + (from - origin) / scale) / step);
        for (int i = 0; i < 1 + (to - from) / (step * scale); ++i) {
            const double index = firstIndex + i;
            const double value = index * step;
            const double position = origin + (value - start) * scale;
            const bool labelled = std::fmod(index, 5) == 0;
            painter.drawLine(QPointF(position, thickness - 1), QPointF(position, thickness - (labelled ? 7 : 4)));
            if (labelled)
                painter.drawText(QPointF(position + 3, fontMetrics().ascent()), locale().toString(value, 'f', 2));
        }
    }

private:
    ImageCanvas *m_image;
    Qt::Orientation m_orientation;
};

class DisplaySpinBox : public QDoubleSpinBox
{
public:
    using QDoubleSpinBox::QDoubleSpinBox;

protected:
    QString textFromValue(double value) const override
    {
        auto format = locale();
        if (!isGroupSeparatorShown())
            format.setNumberOptions(format.numberOptions() | QLocale::OmitGroupSeparator);
        return format.toString(value, 'f', 2);
    }

    double valueFromText(const QString &text) const override
    {
        auto entered = text.trimmed();
        if (!prefix().isEmpty() && entered.startsWith(prefix()))
            entered.remove(0, prefix().size());
        if (!suffix().isEmpty() && entered.endsWith(suffix()))
            entered.chop(suffix().size());
        // Accepting an untouched formatted value must not round the model.
        return entered.trimmed() == textFromValue(value()) ? value() : QDoubleSpinBox::valueFromText(text);
    }
};

class AreaMillimeters final : public DisplaySpinBox
{
public:
    using DisplaySpinBox::DisplaySpinBox;

    QSize minimumSizeHint() const override
    {
        auto size = DisplaySpinBox::minimumSizeHint();
        size.setWidth(fontMetrics().horizontalAdvance(u"000.00 mm"_s) + 32);
        return size;
    }

    QSize sizeHint() const override { return minimumSizeHint(); }
};

class ZoomPercent final : public DisplaySpinBox
{
public:
    using DisplaySpinBox::DisplaySpinBox;

protected:
    QString textFromValue(double value) const override
    {
        auto text = DisplaySpinBox::textFromValue(value);
        const auto point = locale().decimalPoint();
        const auto zero = locale().zeroDigit();
        if (text.contains(point)) {
            while (text.endsWith(zero))
                text.chop(zero.size());
            if (text.endsWith(point))
                text.chop(point.size());
        }
        return text;
    }
};

QToolButton *viewButton(const QString &name, QLatin1StringView icon, const QString &tooltip, QWidget *parent)
{
    auto *tool = new QToolButton(parent);
    ToolbarIcons::set(tool, icon);
    tool->setText(name);
    tool->setToolButtonStyle(Qt::ToolButtonIconOnly);
    tool->setAccessibleName(name);
    tool->setToolTip(name + u'\n' + tooltip);
    tool->setAutoRaise(true);
    tool->setEnabled(false);
    return tool;
}

void addViewTool(QToolBar *bar, const QString &title, QLatin1StringView icon, const QString &fallback,
                 const QString &tooltip)
{
    auto *action = bar->addAction(title);
    ToolbarIcons::set(action, bar, icon);
    action->setIconText(fallback);
    action->setToolTip(title + u'\n' + tooltip);
    action->setEnabled(false);
}

} // namespace

ScanView::ScanView(Kind kind, QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    m_image = new ImageCanvas(this);
    if (kind == Kind::Result)
        m_diagnostics = new ImageDiagnostics(this);
    layout->addWidget(createToolbar(kind));
    if (kind == Kind::Preview) {
        layout->addWidget(createAreaFields());
        connect(m_image, &ImageCanvas::selectionEdited, this, &ScanView::setSelection);
    }

    auto *frame = new QFrame(this);
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setAutoFillBackground(true);
    frame->setBackgroundRole(QPalette::Window);
    auto *stage = new QGridLayout(frame);
    const int inset = qMax(1, style()->pixelMetric(QStyle::PM_DefaultFrameWidth));
    stage->setContentsMargins(inset, inset, inset, inset);
    stage->setSpacing(0);

    if (kind == Kind::Preview) {
        auto *unit = new QLabel(tr("mm"), frame);
        unit->setAlignment(Qt::AlignCenter);
        stage->addWidget(unit, 0, 0);
        auto *horizontal = new MillimeterRuler(m_image, Qt::Horizontal, frame);
        horizontal->setObjectName(u"horizontalRuler"_s);
        horizontal->setAccessibleName(tr("Horizontal ruler in millimeters"));
        stage->addWidget(horizontal, 0, 1);
        auto *vertical = new MillimeterRuler(m_image, Qt::Vertical, frame);
        vertical->setObjectName(u"verticalRuler"_s);
        vertical->setAccessibleName(tr("Vertical ruler in millimeters"));
        stage->addWidget(vertical, 1, 0);
        connect(m_image, &ImageCanvas::viewChanged, unit, [unit, image = m_image] {
            unit->setVisible(image->physicalRaster().isValid());
        });
        unit->hide();
    }
    stage->setColumnStretch(1, 1);
    stage->setRowStretch(1, 1);

    auto *canvas = new QFrame(frame);
    canvas->setObjectName(u"imageCanvas"_s);
    canvas->setFrameShape(QFrame::StyledPanel);
    canvas->setBackgroundRole(QPalette::Base);
    canvas->setAutoFillBackground(true);
    auto *contents = new QVBoxLayout(canvas);
    contents->setContentsMargins(0, 0, 0, 0);
    m_content = new QStackedWidget(canvas);
    contents->addWidget(m_content, 1);
    auto *placeholder = new QWidget(m_content);
    auto *empty = new QVBoxLayout(placeholder);
    empty->addStretch(1);
    empty->addWidget(new EmptyImageIcon(placeholder), 0, Qt::AlignHCenter);
    auto *emptyMessage = new QLabel(kind == Kind::Preview ? tr("No preview yet") : tr("No scan result yet"), placeholder);
    emptyMessage->setAlignment(Qt::AlignCenter);
    empty->addWidget(emptyMessage);
    empty->addStretch(1);
    m_content->addWidget(placeholder);
    m_content->addWidget(m_image);
    m_image->setObjectName(u"scanImage"_s);
    m_image->setAccessibleName(kind == Kind::Preview ? tr("Preview image") : tr("Scanned image"));
    m_image->setToolTip(kind == Kind::Preview
        ? tr("Drag with the left button to select or resize. Use the middle button to pan and the wheel to zoom. "
             "Arrow keys move a selection by 0.1 mm, or 1 mm with Shift. Ctrl+arrow keys scroll.")
        : tr("Roll the mouse wheel to zoom around the pointer. Drag to move the image."));
    m_metadata = new QLabel(canvas);
    m_metadata->setObjectName(u"scanMetadata"_s);
    m_metadata->setAlignment(Qt::AlignCenter);
    m_metadata->setTextFormat(Qt::PlainText);
    m_metadata->setWordWrap(true);
    m_metadata->hide();
    contents->addWidget(m_metadata);

    stage->addWidget(canvas, 1, 1);
    m_imageRow = new QHBoxLayout;
    m_imageRow->addWidget(frame, 1);
    layout->addLayout(m_imageRow, 1);
    if (m_diagnostics)
        layout->addWidget(m_diagnostics);
}

const Capture::PageRef &ScanView::page() const
{
    return m_profiledPage ? m_profiledPage : m_image->page();
}

void ScanView::setPage(Capture::PageRef page, bool keepStaleSelection, int clockwiseTurns)
{
    m_profiledPage.reset();
    const bool ready = bool(page);
    if (m_areaNotice) {
        const auto mapping = page ? ScanGeometry::mapRaster(page->image()) : ScanGeometry::RasterMapping{};
        m_raster = mapping.area;
        m_previewApproximate = mapping.approximate;
        m_previewAccepted = page ? ScanGeometry::millimeters(page->image().geometry) : QRectF{};
        m_previewCurrent = ready;
        if (!m_selectionCurrent && !keepStaleSelection)
            clearSelection();
    }
    if (m_diagnostics) {
        m_diagnostics->setPage(page);
        m_diagnosticsAction->setEnabled(ready);
        m_diagnostics->setVisible(ready && m_diagnosticsAction->isChecked());
    }
    m_image->setPage(std::move(page), clockwiseTurns);
    m_content->setCurrentIndex(ready ? 1 : 0);
    if (m_areaNotice)
        updateArea();
    for (auto *button : std::as_const(m_zoomButtons))
        button->setEnabled(ready);
    m_metadata->setVisible(ready);
    if (!ready) {
        m_metadata->clear();
        return;
    }

    const auto &image = m_image->page()->image();
    const auto &frame = image.frames.front();
    const auto color = frame.format == Capture::Format::Gray ? tr("Grayscale") : tr("RGB");
    const bool swapped = clockwiseTurns % 2;
    const auto rasterWidth = swapped ? frame.height() : frame.width;
    const auto rasterHeight = swapped ? frame.width : frame.height();
    const auto &multi = m_image->page()->multiSampling();
    QStringList details;
    if (multi) {
        details << tr("Multi-scan (%1 of %2 scans used)").arg(multi->usedPasses).arg(multi->requestedPasses)
                << tr("%L1 × %L2 px · %3").arg(rasterWidth).arg(rasterHeight).arg(color)
                << tr("Scanner depth %L1 bit per channel · Result precision %L2 bit per channel")
                       .arg(multi->scannerDepth).arg(frame.depth);
    } else {
        details << tr("Validated scan")
                << tr("%L1 × %L2 px · %3 · %L4 bit per channel").arg(rasterWidth).arg(rasterHeight).arg(color).arg(frame.depth);
    }
    details << tr("%L1 bytes").arg(image.bytes);
    auto xDpi = image.startedGeometry && image.startedGeometry->xDpi ? image.startedGeometry->xDpi : image.geometry.xDpi;
    auto yDpi = image.startedGeometry && image.startedGeometry->yDpi ? image.startedGeometry->yDpi : image.geometry.yDpi;
    if (swapped)
        std::swap(xDpi, yDpi);
    if (xDpi && yDpi)
        details.append(tr("%L1 × %L2 dpi").arg(*xDpi).arg(*yDpi));
    else if (xDpi)
        details.append(tr("Horizontal resolution: %L1 dpi").arg(*xDpi));
    else if (yDpi)
        details.append(tr("Vertical resolution: %L1 dpi").arg(*yDpi));
    const auto area = ScanGeometry::millimeters(image.geometry);
    if (area.isValid())
        details.append(tr("Reported scanner area %L1, %L2 · %L3 × %L4 mm")
                           .arg(area.x(), 0, 'f', 2).arg(area.y(), 0, 'f', 2)
                           .arg(area.width(), 0, 'f', 2).arg(area.height(), 0, 'f', 2));
    const auto mapping = ScanGeometry::mapRaster(image);
    if (mapping.approximate)
        details.append(tr("Nominal raster extent %L1 × %L2 mm")
                        .arg(mapping.area.width(), 0, 'f', 2).arg(mapping.area.height(), 0, 'f', 2));
    m_metadata->setText(details.join(u"  ·  "_s));
}

void ScanView::addDocumentPanel(QWidget *panel)
{
    m_imageRow->addWidget(panel);
}

void ScanView::setDocumentPanelChecked(bool checked)
{
    const QSignalBlocker blocker(m_documentPanel);
    m_documentPanel->setChecked(checked);
}

void ScanView::setDocumentPanelEnabled(bool enabled)
{
    m_documentPanel->setEnabled(enabled);
}

void ScanView::setProfileEditable(bool editable)
{
    if (m_scannerProfile) {
        m_scannerProfile->setEnabled(editable && bool(page()));
        m_scannerProfile->setToolTip(page() && !page()->iccProfile().isEmpty()
            ? tr("Manage the attached scanner ICC profile.") : tr("Assign a scanner ICC profile to the scan result."));
    }
}

bool ScanView::assignScannerProfile(QByteArray profile)
{
    if (!page())
        return false;
    auto attached = page()->withScannerProfile(std::move(profile));
    if (!attached)
        return false;
    // Keep the canvas and diagnostics attached to the same samples.
    m_profiledPage = std::move(attached);
    return true;
}

QWidget *ScanView::createAreaFields()
{
    auto *panel = new QWidget(this);
    auto *grid = new QGridLayout(panel);
    grid->setContentsMargins(0, 0, 0, 0);
    const QStringList labels{tr("X"), tr("Y"), tr("Width"), tr("Height")};
    const QStringList ids{u"areaX"_s, u"areaY"_s, u"areaWidth"_s, u"areaHeight"_s};
    for (size_t i = 0; i < m_fields.size(); ++i) {
        auto *label = new QLabel(labels[i], panel);
        auto *field = new AreaMillimeters(panel);
        m_fields[i] = field;
        field->setObjectName(ids[i]);
        field->setAccessibleName(tr("%1 in millimeters").arg(labels[i]));
        field->setSuffix(tr(" mm"));
        field->setDecimals(12);
        field->setSingleStep(0.1);
        field->setKeyboardTracking(false);
        field->setEnabled(false);
        field->setRange(-1e12, 1e12);
        label->setBuddy(field);
        grid->addWidget(label, int(i / 2), int(i % 2) * 2);
        grid->addWidget(field, int(i / 2), int(i % 2) * 2 + 1);
        connect(field, &QDoubleSpinBox::valueChanged, this, [this, i](double value) { editField(i, value); });
    }
    m_areaNotice = new QLabel(panel);
    m_areaNotice->setObjectName(u"previewGeometryStatus"_s);
    m_areaNotice->setWordWrap(true);
    grid->addWidget(m_areaNotice, 2, 0, 1, 4);
    updateArea();
    return panel;
}

void ScanView::setAreaContext(QRectF bounds, bool changed)
{
    m_bounds = bounds;
    if (changed) {
        m_previewCurrent = false;
        m_selectionCurrent = !m_selection.isValid();
    }
    updateArea();
}

void ScanView::setAreaEditable(bool editable, bool canClear)
{
    if (m_areaEditable == editable && m_canClear == canClear)
        return;
    m_areaEditable = editable;
    m_canClear = canClear;
    updateArea();
}

void ScanView::setSafetyMargin(double margin)
{
    m_margin = margin;
    updateArea();
}

bool ScanView::restoreProfileArea(QRectF area)
{
    auto limits = m_bounds;
    if (m_previewCurrent && page())
        limits = selectionBounds();
    if (area.isValid() && !ScanGeometry::covers(limits, area))
        return false;
    setSelection(area);
    return true;
}

void ScanView::clearSelection()
{
    setSelection({});
}

void ScanView::setSelection(QRectF selection)
{
    m_selection = selection;
    m_selectionCurrent = true;
    updateArea();
    emit areaChanged();
}

QRectF ScanView::selectionBounds() const
{
    if (!page())
        return m_bounds;
    return m_previewCurrent ? m_bounds.intersected(m_raster).intersected(m_previewAccepted) : QRectF{};
}

void ScanView::editField(size_t field, double value)
{
    const auto limits = selectionBounds();
    if (!m_areaEditable || !limits.isValid() || !m_selectionCurrent
        || (m_selection.isValid() && !ScanGeometry::covers(limits, m_selection)))
        return;
    auto area = m_selection.isValid() ? m_selection : limits;
    const double minWidth = std::min(0.01, limits.width());
    const double minHeight = std::min(0.01, limits.height());
    switch (field) {
    case 0:
        area.moveLeft(std::max(limits.left(), std::min(value, limits.right() - area.width())));
        break;
    case 1:
        area.moveTop(std::max(limits.top(), std::min(value, limits.bottom() - area.height())));
        break;
    case 2:
        area.setWidth(std::clamp(value, minWidth, std::max(minWidth, limits.right() - area.left())));
        break;
    case 3:
        area.setHeight(std::clamp(value, minHeight, std::max(minHeight, limits.bottom() - area.top())));
        break;
    }
    setSelection(area);
}

void ScanView::updateArea()
{
    const auto raster = m_previewCurrent ? m_raster : QRectF{};
    const auto limits = selectionBounds();
    const auto selection = m_selectionCurrent ? m_selection : QRectF{};
    m_image->setPhysicalArea(raster, limits, m_areaEditable && m_selectionCurrent
                            && (!selection.isValid() || ScanGeometry::covers(limits, selection)));
    m_image->setSelection(selection, m_margin);
    m_pan->setEnabled(bool(page()));
    m_clear->setEnabled(m_canClear && m_selection.isValid());

    const auto area = m_selection.isValid() ? m_selection : limits;
    const std::array values{area.x(), area.y(), area.width(), area.height()};
    const bool enabled = m_areaEditable && limits.isValid() && m_selectionCurrent
        && (!selection.isValid() || ScanGeometry::covers(limits, selection));
    for (size_t i = 0; i < values.size(); ++i) {
        auto *field = m_fields[i];
        const QSignalBlocker block(field);
        field->setEnabled(enabled);
        field->setValue(values[i]);
    }

    QString notice;
    if (!m_selectionCurrent)
        notice = tr("Scanner geometry changed. Clear the old area or make a new preview.");
    else if (page() && !m_previewCurrent)
        notice = tr("This preview belongs to previous scanner settings. Make a new preview for physical selection.");
    else if (hasUnmappedPreview())
        notice = tr("Physical selection is unavailable for this preview. You can scan the whole flatbed.");
    else if (m_previewCurrent && m_previewApproximate)
        notice = tr("Rulers use the reported origin and DPI with the delivered raster. Physical coverage is approximate.");
    if (selection.isValid() && limits.isValid() && m_margin > 0
        && !ScanGeometry::covers(limits, ScanGeometry::expanded(selection, m_margin))) {
        if (!notice.isEmpty())
            notice += u' ';
        notice += tr("The scanner boundary limits the safety margin.");
    }
    m_areaNotice->setText(notice);
    m_areaNotice->setVisible(!notice.isEmpty());
}

QWidget *ScanView::createToolbar(Kind kind)
{
    auto *bar = new QWidget(this);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);

    const auto addZoom = [&](const QString &name, QLatin1StringView icon, const QString &tooltip, const QString &id, auto action) {
        auto *button = viewButton(name, icon, tooltip, bar);
        button->setObjectName(id);
        connect(button, &QToolButton::clicked, m_image, action);
        m_zoomButtons.append(button);
        row->addWidget(button);
    };
    addZoom(tr("Zoom out"), "zoom-out"_L1, tr("Reduce magnification around the center."), u"zoomOut"_s,
            [this] { m_image->zoomBy(1 / 1.25); });
    addZoom(tr("Zoom in"), "zoom-in"_L1, tr("Increase magnification around the center."), u"zoomIn"_s,
            [this] { m_image->zoomBy(1.25); });
    auto *zoom = new ZoomPercent(bar);
    zoom->setObjectName(u"zoomPercent"_s);
    zoom->setAccessibleName(tr("Zoom percentage"));
    zoom->setDecimals(8);
    zoom->setRange(0.00000001, 10000);
    zoom->setSingleStep(5);
    zoom->setSuffix(tr("%", "Zoom percentage suffix"));
    zoom->setValue(100);
    zoom->setButtonSymbols(QAbstractSpinBox::NoButtons);
    zoom->setKeyboardTracking(false);
    zoom->setAlignment(Qt::AlignRight);
    zoom->setToolTip(tr("Enter a zoom percentage for this view."));
    connect(zoom, &QDoubleSpinBox::valueChanged, m_image, &ImageCanvas::setZoomPercent);
    connect(m_image, &ImageCanvas::zoomChanged, zoom, [zoom](qreal percent) {
        const QSignalBlocker updating(zoom);
        zoom->setValue(percent);
    });
    row->addWidget(zoom);
    addZoom(tr("Fit to view"), "zoom-fit"_L1,
            tr("Show the entire image using the scanner’s pixel proportions."), u"zoomFit"_s, &ImageCanvas::fitToView);
    addZoom(tr("Actual pixels"), "zoom-actual"_L1,
            tr("Show one source pixel per physical display pixel."), u"zoomActual"_s, &ImageCanvas::actualPixels);

    auto *tools = new QToolBar(bar);
    tools->setMovable(false);
    tools->setFloatable(false);
    const int iconSize = style()->pixelMetric(QStyle::PM_SmallIconSize);
    tools->setIconSize({iconSize, iconSize});
    row->addWidget(tools, 1);

    if (kind == Kind::Preview) {
        tools->setAccessibleName(tr("Scan preview tools"));
        m_pan = tools->addAction(tr("Pan preview"));
        ToolbarIcons::set(m_pan, tools, "pan"_L1);
        m_pan->setCheckable(true);
        m_pan->setEnabled(false);
        m_pan->setToolTip(tr("Use the left mouse button to pan the preview. The middle button always pans."));
        connect(m_pan, &QAction::toggled, m_image, &ImageCanvas::setPanMode);
        m_clear = tools->addAction(tr("Clear area"));
        ToolbarIcons::set(m_clear, tools, "clear-area"_L1);
        m_clear->setEnabled(false);
        m_clear->setToolTip(tr("Clear the selection and use the main scanner settings."));
        connect(m_clear, &QAction::triggered, this, &ScanView::clearSelection);
        auto *clearShortcut = new QAction(this);
        clearShortcut->setShortcut(QKeySequence(Qt::Key_Delete));
        clearShortcut->setShortcutContext(Qt::WidgetShortcut);
        m_image->addAction(clearShortcut);
        connect(clearShortcut, &QAction::triggered, m_clear, &QAction::trigger);
    } else {
        tools->setAccessibleName(tr("Scan result tools"));
        const auto resultUnavailable = tr("This control requires a scanned result.");
        m_diagnosticsAction = tools->addAction(tr("Histogram"));
        m_diagnosticsAction->setObjectName(u"toggleDiagnostics"_s);
        ToolbarIcons::set(m_diagnosticsAction, tools, "histogram"_L1);
        if (auto *button = qobject_cast<QToolButton *>(tools->widgetForAction(m_diagnosticsAction))) {
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            button->setAccessibleName(tr("Histogram and clipping"));
        }
        m_diagnosticsAction->setToolTip(tr("Show or hide the histogram and clipping percentages."));
        m_diagnosticsAction->setCheckable(true);
        m_diagnosticsAction->setChecked(QSettings().value(u"ImageView/diagnosticsVisible"_s, false).toBool());
        m_diagnosticsAction->setEnabled(false);
        connect(m_diagnosticsAction, &QAction::toggled, this, [this](bool visible) {
            QSettings().setValue(u"ImageView/diagnosticsVisible"_s, visible);
            m_diagnostics->setVisible(visible && bool(page()));
        });
        m_scannerProfile = tools->addAction(tr("ICC profile…"));
        m_scannerProfile->setObjectName(u"scannerIccProfile"_s);
        ToolbarIcons::set(m_scannerProfile, tools, "color"_L1);
        m_scannerProfile->setEnabled(false);
        m_scannerProfile->setToolTip(tr("Assign a scanner ICC profile to the scan result."));
        connect(m_scannerProfile, &QAction::triggered, this, &ScanView::scannerProfileRequested);
        addViewTool(tools, tr("Automatic and manual deskew"), "deskew"_L1, tr("Deskew"), resultUnavailable);
        addViewTool(tools, tr("Crop result"), "crop"_L1, tr("Crop"), resultUnavailable);
        addViewTool(tools, tr("Compare original and corrected result"), "compare"_L1, tr("Compare"), resultUnavailable);
        m_documentPanel = tools->addAction(tr("PDF pages"));
        m_documentPanel->setObjectName(u"togglePdfPages"_s);
        m_documentPanel->setToolTip(tr("Show or hide the PDF page list. Start a document with the current scan, if available."));
        m_documentPanel->setCheckable(true);
        ToolbarIcons::set(m_documentPanel, tools, "pdf-pages"_L1);
        if (auto *button = qobject_cast<QToolButton *>(tools->widgetForAction(m_documentPanel)))
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        connect(m_documentPanel, &QAction::toggled, this, &ScanView::documentPanelToggled);
    }
    return bar;
}

} // namespace NanoScanStudio
