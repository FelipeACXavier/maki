#include "canvas_control_widget.h"

#include <QApplication>
#include <QGraphicsOpacityEffect>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QHBoxLayout>
#include <QPropertyAnimation>
#include <QTimer>

#include "app_configs.h"
#include "control_widget.h"
#include "logging.h"
#include "widgets/frame.h"

CanvasControlWidget::CanvasControlWidget(std::function<void()> dismissed, QGraphicsItem* parent)
    : QGraphicsProxyWidget(parent)
    , mDismissed(std::move(dismissed))
{
  setFlag(QGraphicsItem::ItemIsFocusable, true);
  setFocusPolicy(Qt::StrongFocus);

  mFrame = new StyledFrame();
  mFrame->setBackgroundRole(StyledFrame::BackgroundRole::Custom);
  mFrame->setCustomBackgroundColor(Qt::transparent);
  mFrame->setBorderRole(StyledFrame::BorderRole::Highlight);

  mFrameLayout = new QHBoxLayout(mFrame);

  if (const auto* qlementineStyle = oclero::qlementine::appStyle())
  {
    const auto theme = qlementineStyle->theme();

    mFrame->setRadius(theme.borderRadius);
    mFrame->setBorderWidth(theme.tabBarPaddingTop);

    mFrameLayout->setContentsMargins(0, 0, 0, 0);
    mFrameLayout->setSpacing(0);
  }

  QGraphicsProxyWidget::setWidget(mFrame);

  setZValue(1000);

  // --------------------------------------------------------------------------
  // Fade timer
  mFadeTimer = new QTimer(this);
  mFadeTimer->setSingleShot(true);
  mFadeTimer->setInterval(FADE_DELAY_MS);

  connect(mFadeTimer, &QTimer::timeout, this, &CanvasControlWidget::startFadeOut);

  // --------------------------------------------------------------------------
  // Fade animation
  auto* opacityEffect = new QGraphicsOpacityEffect(this);
  opacityEffect->setOpacity(1.0);
  setGraphicsEffect(opacityEffect);

  mFadeAnimation = new QPropertyAnimation(opacityEffect, "opacity", this);
  connect(mFadeAnimation, &QPropertyAnimation::finished, this, [this, opacityEffect]() {
    if (opacityEffect->opacity() > 0.0)
      return;

    if (mDismissed)
      mDismissed();
  });
}

bool CanvasControlWidget::permanent() const
{
  return mProperties.fadingMode != ControlProperties::FadingMode::Fading && mProperties.fadingMode != ControlProperties::FadingMode::FadesWithDelay;
}

void CanvasControlWidget::setTouring()
{
  mTouring = true;
}

maki::ControlWidget* CanvasControlWidget::controlWidget() const
{
  return mControls.data();
}

void CanvasControlWidget::setControlWidget(maki::ControlWidget* controls, const ControlProperties& properties)
{
  if (!controls)
    return;

  mProperties = properties;

  if (mControls)
  {
    QObject::disconnect(mControls.data(), nullptr, this, nullptr);
    mFrameLayout->removeWidget(mControls.data());
    mControls->removeEventFilter(this);
    mControls->setParent(nullptr);
    mControls = nullptr;
  }

  if (mFadeTimer)
    mFadeTimer->setInterval(mProperties.fadeDelayMs);

  mControls = controls;
  mControls->setParent(mFrame);
  mControls->installEventFilter(this);

  mFrameLayout->insertWidget(0, mControls.data());

  // Force the QWidget layout to calculate its contents.
  mFrameLayout->invalidate();
  mFrameLayout->activate();

  const QSize size = mFrameLayout->sizeHint();
  mFrame->setFixedSize(size);

  // Synchronize QGraphicsProxyWidget geometry explicitly.
  resize(size);

  connect(controls, &maki::ControlWidget::dismissed, this, [this] {
    cancelFadeOut();

    if (mDismissed)
      mDismissed();
  });

  if (mFadeTimer && !permanent())
    mFadeTimer->start();
}

bool CanvasControlWidget::eventFilter(QObject* watched, QEvent* event)
{
  switch (event->type())
  {
    case QEvent::UpdateRequest:
    case QEvent::Paint:
    case QEvent::LayoutRequest:
      update();
      if (scene())
        scene()->update(sceneBoundingRect());
      break;
    default:
      break;
  }

  return QGraphicsProxyWidget::eventFilter(watched, event);
}

void CanvasControlWidget::hoverEnterEvent(QGraphicsSceneHoverEvent* event)
{
  mMouseInside = true;
  cancelFadeOut();
  QGraphicsProxyWidget::hoverEnterEvent(event);
}

void CanvasControlWidget::hoverLeaveEvent(QGraphicsSceneHoverEvent* event)
{
  mMouseInside = false;

  // Don't disappear immediately when the user accidentally moves a few pixels away from the popup.
  if (mFadeTimer)
    mFadeTimer->start();

  QGraphicsProxyWidget::hoverLeaveEvent(event);
}

void CanvasControlWidget::startFadeOut()
{
  if (mProperties.fadingMode == ControlProperties::FadingMode::NoFade || mMouseInside)
    return;

  auto* effect = qobject_cast<QGraphicsOpacityEffect*>(graphicsEffect());
  if (!effect)
  {
    // If there is not effect, just dismiss immediatelly
    if (mDismissed)
      mDismissed();

    return;
  }

  // Always reset the opacity before starting the animation
  effect->setOpacity(1.0);

  mFadeAnimation->stop();
  mFadeAnimation->setDuration(mProperties.fadeDurationMs);
  mFadeAnimation->setStartValue(effect->opacity());
  mFadeAnimation->setEndValue(0.0);
  mFadeAnimation->start();
}

void CanvasControlWidget::cancelFadeOut()
{
  if (permanent())
    return;

  if (mFadeTimer)
    mFadeTimer->stop();

  if (mFadeAnimation)
    mFadeAnimation->stop();
}

bool CanvasControlWidget::hideControl()
{
  if (mTouring)
    return true;

  startFadeOut();
  return !permanent();
}

void CanvasControlWidget::activate()
{
  if (!mControls)
    return;

  mControls->activate();

  if (mControls->focusPolicy() == Qt::NoFocus)
    return;

  if (auto* s = scene())
  {
    for (auto* view : s->views())
    {
      if (view->isVisible())
      {
        view->setFocus(Qt::OtherFocusReason);
        break;
      }
    }

    s->setFocus(Qt::OtherFocusReason);
    s->setFocusItem(this, Qt::OtherFocusReason);
  }

  mControls->setFocus(Qt::OtherFocusReason);
}

const ControlProperties& CanvasControlWidget::properties() const
{
  return mProperties;
}

void CanvasControlWidget::fitToViewport(const QGraphicsView* view, qreal padding)
{
  if (!view)
  {
    setScale(1.0);
    return;
  }

  const QRectF bounds = boundingRect();

  if (bounds.isEmpty())
    return;

  const QRectF available = QRectF(view->viewport()->rect()).adjusted(padding, padding, -padding, -padding);

  if (available.isEmpty())
    return;

  // Determine the rendered dimensions without the proxy's
  // current scale.
  const qreal currentScale = scale();

  if (currentScale <= 0.0)
    return;

  const QRectF rendered = deviceTransform(view->viewportTransform()).mapRect(bounds);

  const qreal originalWidth = rendered.width() / currentScale;
  const qreal originalHeight = rendered.height() / currentScale;
  if (originalWidth <= 0.0 || originalHeight <= 0.0)
    return;

  // Compensate for canvas zoom to maintain the widget's
  // natural apparent size.
  const qreal zoomScale = std::min(bounds.width() / originalWidth, bounds.height() / originalHeight);
  // Shrink further if the viewport is too small.
  const qreal targetScale = std::min({zoomScale, available.width() / originalWidth, available.height() / originalHeight});
  if (!qFuzzyCompare(scale(), targetScale))
    setScale(targetScale);
}
