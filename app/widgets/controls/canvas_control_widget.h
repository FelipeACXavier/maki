#pragma once

#include <QColor>
#include <QGraphicsProxyWidget>
#include <QPointer>
#include <functional>

#include "app_configs.h"

class QEnterEvent;
class QEvent;
class QHBoxLayout;
class QPropertyAnimation;
class QTimer;
class QWidget;
class QGraphicsView;

class CloseButton;
class StyledFrame;

namespace maki
{
class ControlWidget;
}

struct ControlProperties
{
  enum class FadingMode
  {
    NoFade = 0,
    NoFadeOnHover,
    Fading,
    FadesWithDelay
  };

  FadingMode fadingMode = FadingMode::NoFade;
  int fadeDurationMs = 150;
  int fadeDelayMs = 1000;
  QPointF fixedPosition = {};

  QColor highlightColor;
  Config::ControlPosition position = Config::ControlPosition::Top;
  bool fitToViewport = true;
};

class CanvasControlWidget : public QGraphicsProxyWidget
{
public:
  explicit CanvasControlWidget(std::function<void()> dismissed, QGraphicsItem* parent = nullptr);

  maki::ControlWidget* controlWidget() const;
  void setControlWidget(maki::ControlWidget* controls, const ControlProperties& properties);

  bool hideControl();

  void activate();
  void setTouring();
  bool permanent() const;

  const ControlProperties& properties() const;
  void fitToViewport(const QGraphicsView* view, qreal padding = 12.0);

protected:
  void hoverEnterEvent(QGraphicsSceneHoverEvent* event) override;
  void hoverLeaveEvent(QGraphicsSceneHoverEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

private:
  const int FADE_DELAY_MS = 2000;
  const int FADE_DURATION_MS = 150;

  StyledFrame* mFrame = nullptr;
  QHBoxLayout* mFrameLayout = nullptr;
  QPointer<maki::ControlWidget> mControls = nullptr;
  CloseButton* mCloseButton = nullptr;
  std::function<void()> mDismissed;

  ControlProperties mProperties;
  bool mMouseInside = false;
  QTimer* mFadeTimer = nullptr;
  QPropertyAnimation* mFadeAnimation = nullptr;
  bool mTouring = false;

  void startFadeOut();
  void cancelFadeOut();
};
