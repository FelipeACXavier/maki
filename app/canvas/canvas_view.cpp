#include "canvas_view.h"

#include <QScrollBar>
#include <QShortcut>

#include "app_configs.h"
#include "canvas.h"

static constexpr qreal DEFAULT_ZOOM = 1.0;

CanvasView::CanvasView(QWidget* parent)
    : mDoMousePanning(false)
    , mDoKeyZoom(false)
    , mShowGrid(true)
    , mZoomDelta(0.2)
    , mZoomKey(Qt::Key_Control)
    , mMinZoom(0.2)
    , mMaxZoom(10)
    , mPanButton(Qt::MiddleButton)
{
  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  // TODO(felaze): Evaluate the peformance impact of this
  setViewportUpdateMode(ViewportUpdateMode::FullViewportUpdate);

  setAttribute(Qt::WA_DeleteOnClose);
  setTransformationAnchor(QGraphicsView::AnchorUnderMouse);

  setDragMode(QGraphicsView::RubberBandDrag);
  setAcceptDrops(true);

  setMaxSize();
  centerOn({0, 0});
}

qreal CanvasView::getScale() const
{
  return transform().m11();
}

QPointF CanvasView::getCenter() const
{
  return mapToScene(viewport()->rect().center());
}

void CanvasView::centerOn(const QGraphicsItem* item)
{
  if (item)
    centerOn(item->sceneBoundingRect().center());
}

void CanvasView::centerOn(const QPointF& pos)
{
  QGraphicsView::centerOn(pos);
  emit canvasChanged(getCenter(), getScale());
}

void CanvasView::zoomToRect(const QRectF& rect, qreal padding)
{
  if (!rect.isValid() || rect.isEmpty())
    return;

  padding = qMax(0.0, padding);

  const qreal availableWidth = viewport()->width() - 2.0 * padding;
  const qreal availableHeight = viewport()->height() - 2.0 * padding;

  if (availableWidth <= 0.0 || availableHeight <= 0.0)
    return;

  const qreal scaleX = availableWidth / rect.width();
  const qreal scaleY = availableHeight / rect.height();

  // Preserve the aspect ratio and ensure everything fits.
  const qreal targetScale = qMin(scaleX, scaleY);
  const qreal currentScale = getScale();

  if (currentScale <= 0.0)
    return;

  // zoom() expects a relative scaling factor.
  zoom(targetScale / currentScale);

  // Center the entire rectangle, not just the node.
  centerOn(rect.center());
}

void CanvasView::fitInView(const QRectF& rect, Qt::AspectRatioMode aspectRadioMode)
{
  QGraphicsView::fitInView(rect, aspectRadioMode);
  emit canvasChanged(getCenter(), getScale());
}

void CanvasView::onSettingsChanged(const AppearanceSettings& settings)
{
  mShowGrid = settings.showCanvasGrid;
}

void CanvasView::setScale(qreal scale)
{
  const qreal snapped = quantisedScale(scale);

  if (qFuzzyCompare(getScale(), snapped))
    return;

  QTransform t;
  t.scale(snapped, snapped);

  setTransform(t);
  update();

  emit canvasChanged(getCenter(), getScale());
}

void CanvasView::setMaxSize()
{
  setSceneRect(INT_MIN / 2, INT_MIN / 2, INT_MAX, INT_MAX);
}

void CanvasView::keyPressEvent(QKeyEvent* event)
{
  // Give embedded widgets priority over canvas shortcuts.
  if (scene() && dynamic_cast<QGraphicsProxyWidget*>(scene()->focusItem()))
  {
    QGraphicsView::keyPressEvent(event);
    return;
  }

  if (event->modifiers().testFlag(Qt::ControlModifier))
  {
    switch (event->key())
    {
      case Qt::Key_Plus:
        zoomIn();
        return;

      case Qt::Key_Minus:
        zoomOut();
        return;

      case Qt::Key_Equal:
        resetZoom();
        return;
    }
  }

  QGraphicsView::keyPressEvent(event);
}

void CanvasView::keyReleaseEvent(QKeyEvent* event)
{
  if (event->key() == mZoomKey)
    mDoKeyZoom = false;

  QGraphicsView::keyReleaseEvent(event);
}

void CanvasView::mouseMoveEvent(QMouseEvent* event)
{
  if (mDoMousePanning)
  {
    const QPoint delta = event->pos() - mLastMousePos;

    horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());

    verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());

    mLastMousePos = event->pos();

    emit canvasChanged(getCenter(), getScale());

    event->accept();
    return;
  }

  QGraphicsView::mouseMoveEvent(event);
}

void CanvasView::mousePressEvent(QMouseEvent* event)
{
  if (event->button() == mPanButton)
  {
    setCursor(Qt::ClosedHandCursor);
    mLastMousePos = event->pos();
    mDoMousePanning = true;
  }

  QGraphicsView::mousePressEvent(event);
}

void CanvasView::mouseReleaseEvent(QMouseEvent* event)
{
  if (event->button() == mPanButton)
  {
    setCursor(Qt::ArrowCursor);
    mDoMousePanning = false;
    emit canvasChanged(getCenter(), getScale());
  }

  QGraphicsView::mouseReleaseEvent(event);
}

void CanvasView::wheelEvent(QWheelEvent* event)
{
  if (!event)
    return;

  QGraphicsItem* item = itemAt(event->position().toPoint());
  for (QGraphicsItem* current = item; current; current = current->parentItem())
  {
    if (current->type() == QGraphicsProxyWidget::Type)
    {
      QGraphicsView::wheelEvent(event);
      return;
    }
  }

  // Apply zoom.
  event->angleDelta().y() > 0 ? zoomIn() : zoomOut();
  event->accept();
}

void CanvasView::zoomIn()
{
  zoom(1 + mZoomDelta);
}

void CanvasView::zoomOut()
{
  zoom(1 - mZoomDelta);
}

void CanvasView::resetZoom()
{
  QTransform t;
  const double snapped = quantisedScale(DEFAULT_ZOOM);
  t.scale(snapped, snapped);
  setTransform(t);
  update();
  emit canvasChanged(getCenter(), getScale());
}

void CanvasView::zoom(float scaleFactor)
{
  setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
  const qreal cur = getScale();
  const qreal target = cur * static_cast<qreal>(scaleFactor);
  const qreal snapped = quantisedScale(target);

  // Compute relative factor to apply on top of current transform
  const double rel = snapped / cur;
  if (qFuzzyCompare(rel, 1.0))
    return;

  scale(rel, rel);
  update();
  emit canvasChanged(getCenter(), getScale());
}

qreal CanvasView::quantisedScale(qreal proposedScale) const
{
  const qreal dpr = devicePixelRatioF();
  const qreal S = Config::GRID_SIZE * proposedScale * dpr;

  const qreal k = std::max(1.0, std::round(S));  // avoid 0
  const qreal snapped = (k / (Config::GRID_SIZE * dpr));

  // Clamp to sane limits
  return std::clamp(snapped, mMinZoom, mMaxZoom);
}

void CanvasView::drawBackground(QPainter* p, const QRectF& /* rect */)
{
  if (!mShowGrid)
    return;

  // Save so we dont affect the following calls
  p->save();
  p->setWorldTransform(QTransform());
  p->setRenderHint(QPainter::Antialiasing, false);

  // QPen pen(Qt::gray, 0.5, Qt::DotLine);
  QPen pen(Qt::gray, 0.5);
  pen.setStyle(Qt::CustomDashLine);
  pen.setDashPattern({1, 4});

  pen.setCapStyle(Qt::SquareCap);
  pen.setCosmetic(true);  // Keep line thickness fixed

  p->setPen(pen);

  // Viewport rectangle in device pixels (HiDPI aware)
  const qreal dpr = this->devicePixelRatioF();
  const QRect vp = viewport()->rect();

  const int stepDev = std::max(1, static_cast<int>(std::lround(Config::GRID_SIZE * dpr)));

  for (int xDev = (vp.left() * dpr); xDev <= (vp.right() * dpr); xDev += stepDev)
  {
    const qreal x = xDev / dpr;
    p->drawLine(QPointF(x, vp.top()), QPointF(x, vp.bottom()));
  }

  for (int yDev = (vp.top() * dpr); yDev <= (vp.bottom() * dpr); yDev += stepDev)
  {
    const qreal y = yDev / dpr;
    p->drawLine(QPointF(vp.left(), y), QPointF(vp.right(), y));
  }

  p->restore();
}

void CanvasView::resizeEvent(QResizeEvent* event)
{
  QGraphicsView::resizeEvent(event);
  emit canvasChanged(getCenter(), getScale());
}
