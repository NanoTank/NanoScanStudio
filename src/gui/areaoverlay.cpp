// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagecanvas.h"

#include "scangeometry.h"

#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace NanoScanStudio {
namespace {

enum Handle { Left = 1, Top = 2, Right = 4, Bottom = 8, Move = 16, Draw = 32 };

auto handles(QRectF area)
{
    const auto center = area.center();
    return std::array<std::pair<QPointF, int>, 8>{{
        {area.topLeft(), Left | Top}, {area.topRight(), Right | Top},
        {area.bottomLeft(), Left | Bottom}, {area.bottomRight(), Right | Bottom},
        {{center.x(), area.top()}, Top}, {{area.right(), center.y()}, Right},
        {{center.x(), area.bottom()}, Bottom}, {{area.left(), center.y()}, Left},
    }};
}

QPointF bounded(QPointF point, QRectF limits)
{
    return {std::clamp(point.x(), limits.left(), limits.right()),
            std::clamp(point.y(), limits.top(), limits.bottom())};
}

QRectF moved(QRectF area, QPointF delta, QRectF limits)
{
    if (area.width() > limits.width() || area.height() > limits.height())
        return area;
    limits.setRight(limits.right() - area.width());
    limits.setBottom(limits.bottom() - area.height());
    area.moveTopLeft(bounded(area.topLeft() + delta, limits));
    return area;
}

} // namespace

void ImageCanvas::setPhysicalArea(QRectF raster, QRectF available, bool editable)
{
    editable = editable && available.isValid() && raster.isValid();
    if (m_physicalRaster == raster && m_available == available && m_areaEditable == editable)
        return;
    m_physicalRaster = raster;
    m_available = available;
    m_areaEditable = editable;
    m_selectionDrag = 0;
    viewport()->unsetCursor();
    viewport()->update();
    emit viewChanged();
}

void ImageCanvas::setSelection(QRectF selection, double margin)
{
    if (m_selection == selection && m_margin == margin)
        return;
    m_selection = selection;
    m_margin = margin;
    viewport()->update();
}

QPointF ImageCanvas::viewportPoint(QPointF millimeters) const
{
    const auto image = imageRect();
    const auto distance = millimeters - m_physicalRaster.topLeft();
    return image.topLeft() + QPointF(distance.x() * image.width() / m_physicalRaster.width(),
                                      distance.y() * image.height() / m_physicalRaster.height());
}

QPointF ImageCanvas::physicalPoint(QPointF position) const
{
    const auto image = imageRect();
    const auto distance = position - image.topLeft();
    return m_physicalRaster.topLeft() + QPointF(distance.x() * m_physicalRaster.width() / image.width(),
                                                distance.y() * m_physicalRaster.height() / image.height());
}

QRectF ImageCanvas::viewportRect(QRectF area) const
{
    return QRectF(viewportPoint(area.topLeft()), viewportPoint(area.bottomRight()));
}

int ImageCanvas::selectionHit(QPointF position) const
{
    if (!m_selection.isValid())
        return 0;
    const auto area = viewportRect(m_selection);
    for (const auto &[point, handle] : handles(area))
        if (QRectF(point - QPointF(5, 5), QSizeF(10, 10)).contains(position))
            return handle;
    return area.contains(position) ? Move : 0;
}

void ImageCanvas::updateSelectionCursor(QPointF position)
{
    const auto hit = m_areaEditable && !m_panMode ? selectionHit(position) : 0;
    switch (hit) {
    case Move: viewport()->setCursor(Qt::SizeAllCursor); break;
    case Left:
    case Right: viewport()->setCursor(Qt::SizeHorCursor); break;
    case Top:
    case Bottom: viewport()->setCursor(Qt::SizeVerCursor); break;
    case Left | Top:
    case Right | Bottom: viewport()->setCursor(Qt::SizeFDiagCursor); break;
    case Right | Top:
    case Left | Bottom: viewport()->setCursor(Qt::SizeBDiagCursor); break;
    default: viewport()->unsetCursor(); break;
    }
}

bool ImageCanvas::beginSelection(QPointF position)
{
    if (!imageRect().isValid())
        return false;
    const auto hit = selectionHit(position);
    if (!hit && !viewportRect(m_available).contains(position))
        return false;
    m_initialSelection = m_selection;
    m_selectionAnchor = bounded(physicalPoint(position), m_available);
    m_selectionDrag = hit ? hit : Draw;
    return true;
}

void ImageCanvas::editSelection(QPointF position)
{
    const QPointF point = bounded(physicalPoint(position), m_available);
    const double minWidth = std::min(0.01, m_available.width());
    const double minHeight = std::min(0.01, m_available.height());
    auto area = m_initialSelection;
    if (m_selectionDrag == Draw) {
        area = QRectF(m_selectionAnchor, point).normalized();
    } else if (m_selectionDrag == Move) {
        area = moved(area, point - m_selectionAnchor, m_available);
    } else {
        const auto delta = point - m_selectionAnchor;
        if (m_selectionDrag & Left)
            area.setLeft(std::max(m_available.left(), std::min(area.right() - minWidth, area.left() + delta.x())));
        if (m_selectionDrag & Right)
            area.setRight(std::min(m_available.right(), std::max(area.left() + minWidth, area.right() + delta.x())));
        if (m_selectionDrag & Top)
            area.setTop(std::max(m_available.top(), std::min(area.bottom() - minHeight, area.top() + delta.y())));
        if (m_selectionDrag & Bottom)
            area.setBottom(std::min(m_available.bottom(), std::max(area.top() + minHeight, area.bottom() + delta.y())));
    }
    if (area.width() + ScanGeometry::Epsilon >= minWidth && area.height() + ScanGeometry::Epsilon >= minHeight
        && area != m_selection && ScanGeometry::covers(m_available, area)) {
        emit selectionEdited(area);
    }
}

void ImageCanvas::keyPressEvent(QKeyEvent *event)
{
    if (m_areaEditable && !m_panMode && m_selection.isValid() && !(event->modifiers() & Qt::ControlModifier)) {
        const double step = event->modifiers() & Qt::ShiftModifier ? 1 : 0.1;
        QPointF delta;
        switch (event->key()) {
        case Qt::Key_Left: delta.setX(-step); break;
        case Qt::Key_Right: delta.setX(step); break;
        case Qt::Key_Up: delta.setY(-step); break;
        case Qt::Key_Down: delta.setY(step); break;
        default: break;
        }
        if (!delta.isNull()) {
            emit selectionEdited(moved(m_selection, delta, m_available));
            event->accept();
            return;
        }
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void ImageCanvas::paintSelection(QPainter &painter)
{
    if (!m_physicalRaster.isValid() || !m_selection.isValid())
        return;
    const auto rect = viewportRect(m_selection);
    QPainterPath shade;
    shade.addRect(imageRect());
    shade.addRect(rect.intersected(imageRect()));
    painter.fillPath(shade, QColor(0, 0, 0, 72));

    const auto outline = [&](QRectF area, Qt::PenStyle style, QColor foreground) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(Qt::black, 3));
        painter.drawRect(area);
        painter.setPen(QPen(foreground, 1, style));
        painter.drawRect(area);
    };
    if (m_margin > 0) {
        const auto margin = ScanGeometry::expanded(m_selection, m_margin).intersected(m_available);
        if (margin != m_selection && margin.isValid())
            outline(viewportRect(margin), Qt::DashLine, QColor(255, 202, 92));
    }
    outline(rect, Qt::SolidLine, Qt::white);
    for (const auto &[point, handle] : handles(rect)) {
        Q_UNUSED(handle);
        painter.setPen(Qt::black);
        painter.setBrush(Qt::white);
        painter.drawRect(QRectF(point - QPointF(3, 3), QSizeF(6, 6)));
    }
}

} // namespace NanoScanStudio
