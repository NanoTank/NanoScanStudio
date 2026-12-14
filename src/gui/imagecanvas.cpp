// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagecanvas.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPromise>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QThreadPool>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace NanoScanStudio {
namespace {

using ImageDisplay::Tile;
using ImageDisplay::TilePixels;

constexpr qreal MinZoom = 1e-10;
constexpr qreal MaxZoom = 100;
constexpr int ScrollMaximum = 1'000'000'000;

QPointF multiply(QPointF a, QPointF b) { return {a.x() * b.x(), a.y() * b.y()}; }
QPointF divide(QPointF a, QPointF b) { return {a.x() / b.x(), a.y() / b.y()}; }

qint64 sampleStep(qreal scale, int samples)
{
    if (scale >= 1)
        return 1;
    return qint64(std::min(qreal(samples), std::exp2(std::ceil(std::log2(1 / scale)))));
}

int scrollRange(qreal distance)
{
    return int(std::min(qreal(ScrollMaximum), std::ceil(distance)));
}

qreal scrollCenter(int value, const QScrollBar &bar, qreal span, int pixels)
{
    return bar.maximum() == 0 ? pixels / 2.0 : span / 2 + (pixels - span) * (qreal(value) / bar.maximum());
}

QList<Tile> visibleTiles(QRectF area, QPointF center, QSize pixels, qint64 stepX, qint64 stepY)
{
    const qint64 tileWidth = stepX * TilePixels;
    const qint64 tileHeight = stepY * TilePixels;
    const auto index = [](qreal coordinate, qint64 size, int samples) {
        return int(std::clamp(coordinate, 0.0, samples - 1.0) / size);
    };
    const int left = index(area.left(), tileWidth, pixels.width());
    const int top = index(area.top(), tileHeight, pixels.height());
    const int right = index(std::ceil(area.right()) - 1, tileWidth, pixels.width()) + 1;
    const int bottom = index(std::ceil(area.bottom()) - 1, tileHeight, pixels.height()) + 1;
    const int centerX = std::clamp(int(center.x() / tileWidth), left, right - 1);
    const int centerY = std::clamp(int(center.y() / tileHeight), top, bottom - 1);
    const int width = right - left;
    const int height = bottom - top;

    // Bound the plan even for a viewport larger than the cache can hold.
    const int count = int(std::min(qint64(ImageCanvas::CacheTiles), qint64(width) * height));
    QList<Tile> tiles;
    tiles.reserve(count);
    const auto add = [&](int x, int y) {
        if (tiles.size() < count && x >= left && x < right && y >= top && y < bottom)
            tiles.append({x, y, stepX, stepY});
    };
    add(centerX, centerY);
    for (int ring = 1; tiles.size() < count; ++ring) {
        const int xMin = centerX - ring;
        const int xMax = centerX + ring;
        const int yMin = centerY - ring;
        const int yMax = centerY + ring;
        for (int x = std::max(left, xMin); x <= std::min(right - 1, xMax); ++x) {
            add(x, yMin);
            add(x, yMax);
        }
        for (int y = std::max(top, yMin + 1); y <= std::min(bottom - 1, yMax - 1); ++y) {
            add(xMin, y);
            add(xMax, y);
        }
    }
    return tiles;
}

} // namespace

ImageCanvas::ImageCanvas(QWidget *parent)
    : QAbstractScrollArea(parent)
{
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    viewport()->setBackgroundRole(QPalette::Base);
    viewport()->setAutoFillBackground(true);
    viewport()->setMouseTracking(true);

    m_planTimer.setSingleShot(true);
    connect(&m_planTimer, &QTimer::timeout, this, &ImageCanvas::refreshTiles);
    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!m_page)
            return;
        m_fit = false;
        m_center.setX(scrollCenter(value, *horizontalScrollBar(), viewport()->width() / scale().x(), m_pixels.width()));
        updateGeometryAndPlan();
    });
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (!m_page)
            return;
        m_fit = false;
        m_center.setY(scrollCenter(value, *verticalScrollBar(), viewport()->height() / scale().y(), m_pixels.height()));
        updateGeometryAndPlan();
    });
}

ImageCanvas::~ImageCanvas()
{
    cancelTile();
}

void ImageCanvas::setPage(Capture::PageRef page, int clockwiseTurns)
{
    if (m_page == page && m_clockwiseTurns == clockwiseTurns)
        return;
    cancelTile();
    m_visible.clear();
    m_cache.clear();
    m_failed.clear();
    m_page = std::move(page);
    m_clockwiseTurns = clockwiseTurns;
    if (!m_page) {
        m_pixels = {};
        viewport()->update();
        emit viewChanged();
        return;
    }
    const auto &image = m_page->image();
    m_pixels = {image.frames.front().width, int(image.frames.front().height())};
    m_aspect = {1, 1};
    if (image.geometry.xDpi && image.geometry.yDpi) {
        const qreal finest = std::max(*image.geometry.xDpi, *image.geometry.yDpi);
        const QPointF aspect{finest / *image.geometry.xDpi, finest / *image.geometry.yDpi};
        // SANE fixed-point and integer resolution values cannot exceed this ratio.
        if (std::max(aspect.x(), aspect.y()) <= 1e15)
            m_aspect = aspect;
    }
    if (m_clockwiseTurns % 2) {
        m_pixels.transpose();
        m_aspect = {m_aspect.y(), m_aspect.x()};
    }
    fitToView();
}

QPointF ImageCanvas::viewportCenter() const
{
    return {viewport()->width() / 2.0, viewport()->height() / 2.0};
}

QPointF ImageCanvas::scale() const
{
    return (m_native ? QPointF{1, 1} : m_aspect) * (m_zoom / m_dpr);
}

QRectF ImageCanvas::imageRect() const
{
    if (!m_page)
        return {};
    const auto currentScale = scale();
    auto origin = viewportCenter() - multiply(m_center, currentScale);
    if (m_zoom == 1 && currentScale.x() == currentScale.y())
        origin = {std::round(origin.x() * m_dpr) / m_dpr, std::round(origin.y() * m_dpr) / m_dpr};
    const auto size = multiply({qreal(m_pixels.width()), qreal(m_pixels.height())}, currentScale);
    return {origin, QSizeF(size.x(), size.y())};
}

void ImageCanvas::fitToView()
{
    if (!m_page)
        return;
    m_native = false;
    m_fit = true;
    updateGeometryAndPlan();
}

void ImageCanvas::actualPixels()
{
    if (m_page)
        zoomAt(1, viewportCenter(), true);
}

void ImageCanvas::setZoomPercent(qreal percent)
{
    if (m_page && std::isfinite(percent))
        zoomAt(percent / 100, viewportCenter(), m_native);
}

void ImageCanvas::zoomBy(qreal factor)
{
    if (m_page)
        zoomAt(m_zoom * factor, viewportCenter(), m_native);
}

void ImageCanvas::zoomAt(qreal zoom, QPointF position, bool native)
{
    const auto anchor = divide(position - imageRect().topLeft(), scale());
    m_fit = false;
    m_native = native;
    m_zoom = std::clamp(zoom, MinZoom, MaxZoom);
    m_center = anchor - divide(position - viewportCenter(), scale());
    updateGeometryAndPlan();
}

void ImageCanvas::updateGeometryAndPlan()
{
    if (!m_page)
        return;
    m_dpr = viewport()->devicePixelRatioF();
    if (m_fit) {
        const auto bounds = multiply({qreal(m_pixels.width()), qreal(m_pixels.height())}, m_aspect);
        m_zoom = std::clamp(m_dpr * std::min(viewport()->width() / bounds.x(), viewport()->height() / bounds.y()),
                            std::numeric_limits<qreal>::min(), MaxZoom);
    }
    const auto currentScale = scale();
    const auto span = divide(viewportCenter(), currentScale);
    const auto clampCenter = [](qreal center, qreal halfSpan, int pixels) {
        return halfSpan >= pixels / 2.0 ? pixels / 2.0 : std::clamp(center, halfSpan, pixels - halfSpan);
    };
    m_center = m_fit ? QPointF{m_pixels.width() / 2.0, m_pixels.height() / 2.0}
                     : QPointF{clampCenter(m_center.x(), span.x(), m_pixels.width()),
                               clampCenter(m_center.y(), span.y(), m_pixels.height())};
    updateScrollBars(currentScale);
    emit zoomChanged(zoomPercent());
    emit viewChanged();
    if (isVisible())
        m_planTimer.start(0);
    viewport()->update();
}

void ImageCanvas::updateScrollBars(QPointF currentScale)
{
    const auto setBar = [](QScrollBar &bar, int viewportSize, qreal scale, qreal center, int pixels) {
        const QSignalBlocker block(&bar);
        const qreal distance = std::max(0.0, pixels * scale - viewportSize);
        const int range = scrollRange(distance);
        bar.setRange(0, range);
        bar.setPageStep(viewportSize);
        bar.setSingleStep(std::max(1, viewportSize / 12));
        if (range)
            bar.setValue(int(std::round(range * ((center * scale - viewportSize / 2.0) / distance))));
    };
    setBar(*horizontalScrollBar(), viewport()->width(), currentScale.x(), m_center.x(), m_pixels.width());
    setBar(*verticalScrollBar(), viewport()->height(), currentScale.y(), m_center.y(), m_pixels.height());
}

void ImageCanvas::refreshTiles()
{
    if (!m_page || !isVisible() || viewport()->size().isEmpty())
        return;
    const int physicalColumns = int(std::ceil(viewport()->width() * m_dpr / TilePixels)) + 1;
    const int physicalRows = int(std::ceil(viewport()->height() * m_dpr / TilePixels)) + 1;
    m_cache.setMaxCost(std::min(qint64(CacheTiles), 3LL * physicalColumns * physicalRows));
    const auto currentScale = scale();
    const auto rectangle = imageRect();
    const auto visible = rectangle.intersected(viewport()->rect());
    if (visible.isEmpty())
        return;
    const QRectF samples(divide(visible.topLeft() - rectangle.topLeft(), currentScale),
                         divide(visible.bottomRight() - rectangle.topLeft(), currentScale));
    const qint64 stepX = m_zoom >= 1 ? 1 : sampleStep(currentScale.x() * m_dpr, m_pixels.width());
    const qint64 stepY = m_zoom >= 1 ? 1 : sampleStep(currentScale.y() * m_dpr, m_pixels.height());
    m_visible = visibleTiles(samples, m_center, m_pixels, stepX, stepY);
    for (auto it = m_failed.begin(); it != m_failed.end();) {
        if (!m_visible.contains(*it))
            it = m_failed.erase(it);
        else
            ++it;
    }
    if (m_cancelled && !m_visible.contains(m_rendering))
        cancelTile();
    startNextTile();
    viewport()->update();
}

void ImageCanvas::startNextTile()
{
    if (!m_page || !isVisible() || m_cancelled || m_planTimer.isActive())
        return;
    const auto tile = std::ranges::find_if(m_visible, [this](const Tile &candidate) {
        return !m_cache.contains(candidate) && !m_failed.contains(candidate);
    });
    if (tile == m_visible.end())
        return;
    m_rendering = *tile;
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    auto promise = std::make_shared<QPromise<QImage>>();
    promise->start();
    m_render = new QFutureWatcher<QImage>(this);
    connect(m_render, &QFutureWatcher<QImage>::finished, this, &ImageCanvas::finishTile);
    m_render->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise, page = m_page, request = *tile, cancelled = m_cancelled,
                                         turns = m_clockwiseTurns] {
        auto image = ImageDisplay::renderTile(*page, request, *cancelled, turns);
        promise->addResult(std::move(image));
        promise->finish();
    });
}

void ImageCanvas::finishTile()
{
    if (m_planTimer.isActive()) {
        m_planTimer.stop();
        refreshTiles();
    }
    if (!m_cancelled->load(std::memory_order_relaxed)) {
        auto image = m_render->result();
        if (image.isNull())
            m_failed.insert(m_rendering);
        else
            m_cache.insert(m_rendering, new QImage(std::move(image)));
        viewport()->update();
    }
    m_render->deleteLater();
    m_render = nullptr;
    m_cancelled.reset();
    startNextTile();
}

void ImageCanvas::cancelTile()
{
    if (m_cancelled)
        m_cancelled->store(true, std::memory_order_relaxed);
}

void ImageCanvas::paintEvent(QPaintEvent *event)
{
    if (!m_page)
        return;
    if (viewport()->devicePixelRatioF() != m_dpr) {
        updateGeometryAndPlan();
        return;
    }
    const auto rect = imageRect();
    const QPointF currentScale = scale();
    const qint64 stepX = m_zoom >= 1 ? 1 : sampleStep(currentScale.x() * m_dpr, m_pixels.width());
    const qint64 stepY = m_zoom >= 1 ? 1 : sampleStep(currentScale.y() * m_dpr, m_pixels.height());
    QPainter painter(viewport());
    painter.setClipRect(rect.intersected(viewport()->rect()));
    for (const auto &tile : std::as_const(m_visible)) {
        if (tile.stepX != stepX || tile.stepY != stepY)
            continue;
        const auto *image = m_cache.object(tile);
        if (!image)
            continue;
        const QPointF topLeft = rect.topLeft()
            + multiply({qreal(tile.column * tile.stepX * TilePixels), qreal(tile.row * tile.stepY * TilePixels)}, currentScale);
        const QRectF destination(topLeft, QSizeF(image->width() * stepX * currentScale.x(),
                                               image->height() * stepY * currentScale.y()));
        const auto exposed = destination.intersected(event->rect());
        if (!exposed.isEmpty()) {
            const auto tileScale = multiply(currentScale, {qreal(stepX), qreal(stepY)});
            const QRectF samples(divide(exposed.topLeft() - destination.topLeft(), tileScale),
                                 divide(exposed.bottomRight() - destination.topLeft(), tileScale));
            painter.drawImage(exposed, *image, samples);
        }
    }
    paintSelection(painter);
    if (!m_failed.isEmpty()) {
        painter.setClipping(false);
        painter.setPen(palette().color(QPalette::Text));
        painter.drawText(viewport()->rect(), Qt::AlignCenter, tr("Part of the scan could not be displayed."));
    }
}

void ImageCanvas::resizeEvent(QResizeEvent *event)
{
    QAbstractScrollArea::resizeEvent(event);
    updateGeometryAndPlan();
}

void ImageCanvas::showEvent(QShowEvent *event)
{
    QAbstractScrollArea::showEvent(event);
    updateGeometryAndPlan();
}

void ImageCanvas::hideEvent(QHideEvent *event)
{
    m_planTimer.stop();
    m_dragButton = Qt::NoButton;
    m_selectionDrag = 0;
    viewport()->unsetCursor();
    cancelTile();
    m_visible.clear();
    m_failed.clear();
    m_cache.clear();
    QAbstractScrollArea::hideEvent(event);
}

void ImageCanvas::wheelEvent(QWheelEvent *event)
{
    if (!m_page) {
        event->ignore();
        return;
    }
    if (m_selectionDrag || m_dragButton != Qt::NoButton) {
        event->accept();
        return;
    }
    if (event->modifiers() & Qt::ShiftModifier) {
        auto *bar = horizontalScrollBar();
        const int delta = event->angleDelta().x() ? event->angleDelta().x() : event->angleDelta().y();
        const int pixels = event->pixelDelta().x() ? event->pixelDelta().x() : event->pixelDelta().y();
        bar->setValue(bar->value() - (pixels ? pixels : bar->singleStep() * delta / 120));
        event->accept();
        return;
    }
    const int angle = event->angleDelta().y();
    const int pixels = event->pixelDelta().y();
    if (angle || pixels)
        zoomAt(m_zoom * std::exp2(pixels ? pixels / 240.0 : angle / 480.0), event->position(), m_native);
    else if (event->pixelDelta().x() || event->angleDelta().x())
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() -
            (event->pixelDelta().x() ? event->pixelDelta().x() : horizontalScrollBar()->singleStep() * event->angleDelta().x() / 120));
    event->accept();
}

void ImageCanvas::mousePressEvent(QMouseEvent *event)
{
    if (m_selectionDrag) {
        event->accept();
        return;
    }
    if (m_dragButton == Qt::NoButton && m_areaEditable && !m_panMode
        && event->button() == Qt::LeftButton && beginSelection(event->position())) {
        setFocus(Qt::MouseFocusReason);
        event->accept();
        return;
    }
    if (m_page && m_dragButton == Qt::NoButton && (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton)) {
        m_dragButton = event->button();
        m_dragOrigin = event->position();
        m_dragCenter = m_center;
        viewport()->setCursor(Qt::ClosedHandCursor);
        event->accept();
    } else {
        QAbstractScrollArea::mousePressEvent(event);
    }
}

void ImageCanvas::mouseMoveEvent(QMouseEvent *event)
{
    if (m_selectionDrag) {
        if (event->buttons() & Qt::LeftButton)
            editSelection(event->position());
        else
            m_selectionDrag = 0;
        return;
    }
    if (m_dragButton == Qt::NoButton) {
        updateSelectionCursor(event->position());
        return;
    }
    if (!(event->buttons() & m_dragButton)) {
        m_dragButton = Qt::NoButton;
        viewport()->unsetCursor();
        return;
    }
    m_fit = false;
    m_center = m_dragCenter - divide(event->position() - m_dragOrigin, scale());
    updateGeometryAndPlan();
    event->accept();
}

void ImageCanvas::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_selectionDrag && event->button() == Qt::LeftButton) {
        editSelection(event->position());
        m_selectionDrag = 0;
        event->accept();
        return;
    }
    if (event->button() == m_dragButton) {
        m_dragButton = Qt::NoButton;
        viewport()->unsetCursor();
        event->accept();
    } else {
        QAbstractScrollArea::mouseReleaseEvent(event);
    }
}

} // namespace NanoScanStudio
