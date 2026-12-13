// SPDX-License-Identifier: GPL-3.0-or-later
#include "previewpane.h"

#include <QFrame>
#include <QGridLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QStyle>
#include <QToolButton>

namespace NanoScanStudio {
namespace {

using namespace Qt::StringLiterals;

class PreviewPlaceholderIcon final : public QWidget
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

QToolButton *previewTool(const QString &name, const QString &icon, const QString &fallback,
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

} // namespace

PreviewPane::PreviewPane(QWidget *parent)
    : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto *toolbar = new QHBoxLayout;
    auto *title = new QLabel(tr("Preview"), this);
    auto font = title->font();
    font.setBold(true);
    title->setFont(font);
    toolbar->addWidget(title);
    toolbar->addStretch();

    const auto previewTooltip = tr("This control requires an interactive preview.");
    auto *fit = previewTool(tr("Fit to view"), u"zoom-fit-best"_s, tr("Fit"), previewTooltip, this);
    const auto actualSize = tr("100%");

    toolbar->addWidget(previewTool(tr("Zoom out"), u"zoom-out"_s, u"−"_s, previewTooltip, this));
    toolbar->addWidget(previewTool(tr("Zoom in"), u"zoom-in"_s, u"+"_s, previewTooltip, this));
    toolbar->addWidget(fit);
    toolbar->addWidget(previewTool(actualSize, {}, actualSize, previewTooltip, this));
    toolbar->addSpacing(layout->spacing());
    toolbar->addWidget(previewTool(tr("Select scan area"), u"edit-select"_s, tr("Area"),
                                   tr("Area selection requires an interactive preview."), this));
    const auto deskew = tr("Deskew");
    toolbar->addWidget(previewTool(deskew, u"transform-rotate"_s, deskew, tr("Deskew is unavailable in this version."), this));
    toolbar->addWidget(previewTool(tr("Histogram and clipping"), u"office-chart-bar"_s, tr("Histogram"),
                                   tr("Histogram and clipping indicators require a preview image."), this));
    layout->addLayout(toolbar);

    auto *frame = new QFrame(this);
    frame->setFrameShape(QFrame::StyledPanel);
    frame->setAutoFillBackground(true);
    frame->setBackgroundRole(QPalette::Window);
    auto *stage = new QGridLayout(frame);
    const int inset = qMax(1, style()->pixelMetric(QStyle::PM_DefaultFrameWidth));
    stage->setContentsMargins(inset, inset, inset, inset);
    stage->setSpacing(0);

    const int rulerWidth = style()->pixelMetric(QStyle::PM_SmallIconSize);
    stage->setColumnMinimumWidth(0, rulerWidth);
    stage->setRowMinimumHeight(0, rulerWidth);
    stage->setColumnStretch(1, 1);
    stage->setRowStretch(1, 1);
    auto *horizontalRuler = new QWidget(frame);
    horizontalRuler->setToolTip(tr("The horizontal ruler requires an interactive preview."));
    stage->addWidget(horizontalRuler, 0, 1);
    auto *verticalRuler = new QWidget(frame);
    verticalRuler->setToolTip(tr("The vertical ruler requires an interactive preview."));
    stage->addWidget(verticalRuler, 1, 0);

    auto *canvas = new QFrame(frame);
    canvas->setObjectName(u"previewCanvas"_s);
    canvas->setFrameShape(QFrame::StyledPanel);
    canvas->setBackgroundRole(QPalette::Base);
    canvas->setAutoFillBackground(true);
    auto *empty = new QVBoxLayout(canvas);
    empty->addStretch(1);
    empty->addWidget(new PreviewPlaceholderIcon(canvas), 0, Qt::AlignHCenter);
    auto *message = new QLabel(tr("No preview yet"), canvas);
    message->setAlignment(Qt::AlignCenter);
    empty->addWidget(message);
    empty->addStretch(1);

    stage->addWidget(canvas, 1, 1);
    layout->addWidget(frame, 1);
}

} // namespace NanoScanStudio
