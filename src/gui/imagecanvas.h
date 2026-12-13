// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "activejobstore.h"
#include "imagetile.h"

#include <QAbstractScrollArea>
#include <QCache>
#include <QFutureWatcher>
#include <QSet>
#include <QTimer>

namespace NanoScanStudio {

class ImageCanvas final : public QAbstractScrollArea
{
    Q_OBJECT

public:
    // Covers the visible raster of an 8K viewport, including intersecting border tiles.
    static constexpr int CacheTiles = 576;

    explicit ImageCanvas(QWidget *parent = nullptr);
    ~ImageCanvas() override;
    const Capture::PageRef &page() const { return m_page; }
    void setPage(Capture::PageRef page);

    qreal zoomPercent() const { return m_zoom * 100; }
    QRectF imageRect() const;
    void fitToView();
    void actualPixels();
    void setZoomPercent(qreal percent);
    void zoomBy(qreal factor);

signals:
    void zoomChanged(qreal percent);

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void scrollContentsBy(int, int) override {}

private:
    QPointF scale() const;
    QPointF viewportCenter() const;
    void zoomAt(qreal zoom, QPointF position, bool native);
    void updateGeometryAndPlan();
    void refreshTiles();
    void startNextTile();
    void finishTile();
    void cancelTile();
    void updateScrollBars(QPointF scale);

    Capture::PageRef m_page;
    QSize m_pixels;
    QPointF m_aspect{1, 1};
    QPointF m_center;
    QPointF m_dragOrigin;
    QPointF m_dragCenter;
    Qt::MouseButton m_dragButton = Qt::NoButton;
    qreal m_zoom = 1;
    qreal m_dpr = 1;
    bool m_fit = true;
    bool m_native = false;

    QTimer m_planTimer;
    QList<ImageDisplay::Tile> m_visible;
    QCache<ImageDisplay::Tile, QImage> m_cache{CacheTiles};
    QSet<ImageDisplay::Tile> m_failed;
    QFutureWatcher<QImage> *m_render = nullptr;
    ImageDisplay::Tile m_rendering{};
    std::shared_ptr<std::atomic_bool> m_cancelled;
};

} // namespace NanoScanStudio
