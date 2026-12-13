// SPDX-License-Identifier: GPL-3.0-or-later
#include "scanview.h"

#include <QAction>
#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QSpinBox>
#include <QStyle>
#include <QToolBar>
#include <QToolButton>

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

QToolButton *viewButton(const QString &name, const QString &icon, const QString &fallback,
                        const QString &tooltip, QWidget *parent)
{
    auto *tool = new QToolButton(parent);
    const auto themed = QIcon::fromTheme(icon);
    tool->setIcon(themed);
    tool->setText(themed.isNull() ? fallback : name);
    tool->setToolButtonStyle(themed.isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    tool->setAccessibleName(name);
    tool->setToolTip(name + u'\n' + tooltip);
    tool->setAutoRaise(true);
    tool->setEnabled(false);
    return tool;
}

void addViewTool(QToolBar *bar, const QString &title, const QString &icon, const QString &fallback,
                 const QString &tooltip)
{
    auto *action = bar->addAction(QIcon::fromTheme(icon), title);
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
    layout->addWidget(createToolbar(kind));

    auto *frame = new QFrame(this);
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setAutoFillBackground(true);
    frame->setBackgroundRole(QPalette::Window);
    auto *stage = new QGridLayout(frame);
    const int inset = qMax(1, style()->pixelMetric(QStyle::PM_DefaultFrameWidth));
    stage->setContentsMargins(inset, inset, inset, inset);
    stage->setSpacing(0);

    if (kind == Kind::Preview) {
        const int rulerWidth = style()->pixelMetric(QStyle::PM_SmallIconSize);
        stage->setColumnMinimumWidth(0, rulerWidth);
        stage->setRowMinimumHeight(0, rulerWidth);
        auto *horizontalRuler = new QWidget(frame);
        horizontalRuler->setToolTip(tr("The horizontal ruler requires an interactive preview."));
        stage->addWidget(horizontalRuler, 0, 1);
        auto *verticalRuler = new QWidget(frame);
        verticalRuler->setToolTip(tr("The vertical ruler requires an interactive preview."));
        stage->addWidget(verticalRuler, 1, 0);
    }
    stage->setColumnStretch(1, 1);
    stage->setRowStretch(1, 1);

    auto *canvas = new QFrame(frame);
    canvas->setObjectName(u"imageCanvas"_s);
    canvas->setFrameShape(QFrame::StyledPanel);
    canvas->setBackgroundRole(QPalette::Base);
    canvas->setAutoFillBackground(true);
    auto *empty = new QVBoxLayout(canvas);
    empty->addStretch(1);
    empty->addWidget(new EmptyImageIcon(canvas), 0, Qt::AlignHCenter);
    m_emptyMessage = new QLabel(kind == Kind::Preview ? tr("No preview yet") : tr("No scan result yet"), canvas);
    m_emptyMessage->setAlignment(Qt::AlignCenter);
    empty->addWidget(m_emptyMessage);
    m_metadata = new QLabel(canvas);
    m_metadata->setObjectName(u"scanMetadata"_s);
    m_metadata->setAlignment(Qt::AlignCenter);
    m_metadata->setTextFormat(Qt::PlainText);
    m_metadata->setWordWrap(true);
    m_metadata->hide();
    empty->addWidget(m_metadata);
    empty->addStretch(1);

    stage->addWidget(canvas, 1, 1);
    layout->addWidget(frame, 1);
}

void ScanView::setPage(Capture::PageRef page)
{
    m_page = std::move(page);
    m_emptyMessage->setVisible(!m_page);
    m_metadata->setVisible(bool(m_page));
    if (!m_page) {
        m_metadata->clear();
        return;
    }

    const auto &image = m_page->image();
    const auto &frame = image.frames.front();
    const auto color = frame.format == Capture::Format::Gray ? tr("Grayscale") : tr("RGB");
    QStringList details{tr("Validated scan"),
        tr("%L1 × %L2 px · %3 · %L4 bit per channel").arg(frame.width).arg(frame.height()).arg(color).arg(frame.depth),
        tr("%L1 bytes").arg(image.bytes)};
    if (image.geometry.xDpi && image.geometry.yDpi)
        details.append(tr("%L1 × %L2 dpi").arg(*image.geometry.xDpi).arg(*image.geometry.yDpi));
    else if (image.geometry.xDpi)
        details.append(tr("Horizontal resolution: %L1 dpi").arg(*image.geometry.xDpi));
    else if (image.geometry.yDpi)
        details.append(tr("Vertical resolution: %L1 dpi").arg(*image.geometry.yDpi));
    m_metadata->setText(details.join(u'\n'));
}

QWidget *ScanView::createToolbar(Kind kind)
{
    auto *bar = new QWidget(this);
    auto *row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);

    const auto zoomUnavailable = tr("Image zoom requires an image in this view.");
    row->addWidget(viewButton(tr("Zoom out"), u"zoom-out"_s, u"−"_s, zoomUnavailable, bar));
    row->addWidget(viewButton(tr("Zoom in"), u"zoom-in"_s, u"+"_s, zoomUnavailable, bar));
    auto *zoom = new QSpinBox(bar);
    zoom->setObjectName(u"zoomPercent"_s);
    zoom->setAccessibleName(tr("Zoom percentage"));
    zoom->setRange(1, 9999);
    zoom->setSuffix(tr("%", "Zoom percentage suffix"));
    zoom->setValue(100);
    zoom->setButtonSymbols(QAbstractSpinBox::NoButtons);
    zoom->setKeyboardTracking(false);
    zoom->setAlignment(Qt::AlignRight);
    zoom->setToolTip(tr("Set the zoom percentage for this view. The view needs an image to apply zoom."));
    row->addWidget(zoom);
    row->addWidget(viewButton(tr("Fit to view"), u"zoom-fit-best"_s, tr("Fit"), zoomUnavailable, bar));
    row->addWidget(viewButton(tr("Actual size"), u"zoom-original"_s, tr("100%"), zoomUnavailable, bar));

    auto *tools = new QToolBar(bar);
    tools->setMovable(false);
    tools->setFloatable(false);
    const int iconSize = style()->pixelMetric(QStyle::PM_SmallIconSize);
    tools->setIconSize({iconSize, iconSize});
    row->addWidget(tools, 1);

    if (kind == Kind::Preview) {
        tools->setAccessibleName(tr("Scan preview tools"));
        const auto previewUnavailable = tr("This control requires an interactive preview.");
        addViewTool(tools, tr("Pan preview"), u"transform-move"_s, tr("Pan"), previewUnavailable);
        addViewTool(tools, tr("Select scan area"), u"edit-select"_s, tr("Area"), previewUnavailable);
        addViewTool(tools, tr("Scan geometry"), u"measure"_s, tr("Geometry"), previewUnavailable);
        addViewTool(tools, tr("Safety margin"), u"edit-guides"_s, tr("Margin"), previewUnavailable);
        addViewTool(tools, tr("Preview resolution"), u"configure"_s, tr("Resolution"),
                    tr("Preview resolution requires a connected scanner."));
    } else {
        tools->setAccessibleName(tr("Scan result tools"));
        const auto resultUnavailable = tr("This control requires a scanned result.");
        addViewTool(tools, tr("Histogram and clipping"), u"office-chart-bar"_s, tr("Histogram"), resultUnavailable);
        addViewTool(tools, tr("Color management and corrections"), u"preferences-desktop-color"_s,
                    tr("Color"), resultUnavailable);
        addViewTool(tools, tr("Automatic and manual deskew"), u"transform-rotate"_s, tr("Deskew"), resultUnavailable);
        addViewTool(tools, tr("Crop result"), u"transform-crop"_s, tr("Crop"), resultUnavailable);
        addViewTool(tools, tr("Compare original and corrected result"), u"document-compare"_s, tr("Compare"), resultUnavailable);
    }
    return bar;
}

} // namespace NanoScanStudio
