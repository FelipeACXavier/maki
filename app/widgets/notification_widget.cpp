#include "notification_widget.h"

#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>
#include <oclero/qlementine/widgets/Label.hpp>

#include "app_configs.h"
#include "logging.h"

NotificationWidget::NotificationWidget(const QString& title, const QString& text, logging::LogLevel level, QWidget* parent)
    : StyledFrame(parent)
    , mAlarmSetup(false)
    , mFadeAnim(nullptr)
    , mBody(nullptr)
    , mMinimizeButton(nullptr)
    , mCloseButton(nullptr)
    , mMinimized(false)
    , mPersistent(false)
    , mFadeTime(3000)
    , mOpacity(0.0)
{
  const auto* qlementineStyle = oclero::qlementine::appStyle();
  const auto theme = qlementineStyle->theme();

  setBackgroundRole(StyledFrame::BackgroundRole::Base);
  setBorderRole(StyledFrame::BorderRole::Custom);
  setRadius(theme.borderRadius);
  setBorderWidth(theme.borderWidth);
  setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);

  // Make sure the notifications don't take too much space
  QScreen* screen = this->screen();
  if (!screen)
    screen = QGuiApplication::primaryScreen();

  const auto screenGeomerty = screen->availableGeometry();
  setFixedWidth(screenGeomerty.width() / 7);
  setMaximumHeight(screenGeomerty.height() / 2);

  auto header = new StyledFrame(this);
  header->setBackgroundRole(StyledFrame::BackgroundRole::Midlight);
  header->setBorderRole(StyledFrame::BorderRole::None);
  header->setBorderWidth(2 * theme.borderWidth);
  header->setRadius(theme.borderRadius);

  // Header
  auto* headerLayout = new QHBoxLayout(header);
  headerLayout->setContentsMargins(Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING);
  headerLayout->setSpacing(5);

  auto* titleLabel = new oclero::qlementine::Label(title.size() > 1 ? title : "Notification", header);
  titleLabel->setRole(oclero::qlementine::TextRole::H4);
  titleLabel->setContentsMargins(0, 0, 0, 0);
  titleLabel->setAlignment(Qt::AlignVCenter | Qt::AlignLeft);

  mStatusBadge = new oclero::qlementine::StatusBadgeWidget(header);
  switch (level)
  {
    case logging::LogLevel::Warning:
      setCustomBorderColor(theme.statusColorWarning);
      mStatusBadge->setBadge(oclero::qlementine::StatusBadge::Warning);
      break;
    case logging::LogLevel::Error:
      setCustomBorderColor(theme.statusColorError);
      mStatusBadge->setBadge(oclero::qlementine::StatusBadge::Error);
      break;
    default:
      setCustomBorderColor(theme.statusColorSuccess);
      mStatusBadge->setBadge(oclero::qlementine::StatusBadge::Info);
      break;
  }
  mStatusBadge->setBadgeSize(oclero::qlementine::StatusBadgeSize::Medium);

  mCloseButton = new ClickableIcon(QIcon(":/icons/close.svg"), Config::SMALL_BUTTON_SIZE, header);
  mCloseButton->setFixedSize(Config::MEDIUM_BUTTON_SIZE);

  mMinimizeButton = new ClickableIcon(QIcon(":/icons/arrow-up.svg"), Config::SMALL_BUTTON_SIZE, header);
  mMinimizeButton->setFixedSize(Config::MEDIUM_BUTTON_SIZE);

  headerLayout->addWidget(mStatusBadge, 0, Qt::AlignVCenter);
  headerLayout->addSpacing(Config::CONTENT_PADDING);
  headerLayout->addWidget(titleLabel, 0, Qt::AlignVCenter);
  headerLayout->addStretch();
  headerLayout->addWidget(mMinimizeButton, 0, Qt::AlignVCenter);
  headerLayout->addWidget(mCloseButton, 0, Qt::AlignVCenter);

  // Body
  mBody = new ExpandingWidget(ExpandingWidget::Direction::Up, this);
  mBody->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

  // Since we want to be able to fully collapse, the padding should be set in content layout
  mBody->getContent()->setContentsMargins(Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING);

  if (!text.isEmpty())
  {
    auto* notificationText = new oclero::qlementine::Label(text, mBody);
    notificationText->setRole(oclero::qlementine::TextRole::Default);
    notificationText->setWordWrap(true);

    // Allow the label to shrink to the notification's fixed width.
    notificationText->setMinimumWidth(0);
    notificationText->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    mBody->addCollapsableWidget(notificationText);

    // The notification width is fixed, so we can calculate
    // the available text width directly.
    const int padding = Config::CONTENT_PADDING;
    const int textWidth = qMax(1, width() - 2 * padding);

    // Calculate the actual height required for wrapped text.
    const int textHeight = notificationText->heightForWidth(textWidth);

    // ExpandingWidget requires an explicit expanded height.
    mBody->setExpandedSize(qMax(textHeight, notificationText->fontMetrics().height()) + 2 * padding);
  }

  auto layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->setAlignment(Qt::AlignLeft);

  layout->addWidget(header);
  layout->addWidget(mBody);

  // Opacity effect
  auto* effect = new QGraphicsOpacityEffect(this);
  setGraphicsEffect(effect);

  // Close animation
  mFadeAnim = new QPropertyAnimation(this, "opacity", this);
  mFadeAnim->setDuration(duration());
  mFadeAnim->setStartValue(opacity());
  mFadeAnim->setEndValue(1.0);

  connect(mCloseButton, &ClickableIcon::clicked, this, &NotificationWidget::hideAnimated);
  connect(mMinimizeButton, &ClickableIcon::clicked, this, &NotificationWidget::toggleMinimized);
  connect(mBody, &ExpandingWidget::areaExpanded, [this](ClickableIcon* /* button */) {
    if (mMinimizeButton)
      mMinimizeButton->setIcon(QIcon(":/icons/arrow-up.svg"));
  });
  connect(mBody, &ExpandingWidget::areaCollapsed, [this](ClickableIcon* /* button */) {
    if (mMinimizeButton)
      mMinimizeButton->setIcon(QIcon(":/icons/arrow-down.svg"));
  });
}

int NotificationWidget::duration() const
{
  return 350;
}

void NotificationWidget::setProperties(bool persistent, int fadeTime)
{
  mPersistent = persistent;
  mFadeTime = fadeTime;
}

void NotificationWidget::setupAlarm(int msec)
{
  if (mPersistent || mAlarmSetup)
    return;

  mAlarmSetup = true;
  mAutoCloseTimer.setSingleShot(true);
  mAutoCloseTimer.setInterval(msec);
  connect(&mAutoCloseTimer, &QTimer::timeout, this, &NotificationWidget::hideAnimated);
}

qreal NotificationWidget::opacity() const
{
  return mOpacity;
}

void NotificationWidget::setOpacity(qreal o)
{
  mOpacity = std::clamp(o, 0.0, 1.0);
  if (auto* effect = qobject_cast<QGraphicsOpacityEffect*>(graphicsEffect()))
    effect->setOpacity(o);

  update();
}

void NotificationWidget::setBadge(oclero::qlementine::StatusBadge badge)
{
  if (!mStatusBadge)
    return;

  if (mStatusBadge->badge() == badge)
    return;

  const auto* qlementineStyle = oclero::qlementine::appStyle();
  if (!qlementineStyle)
    return;

  const auto theme = qlementineStyle->theme();
  switch (badge)
  {
    case oclero::qlementine::StatusBadge::Warning:
      setCustomBorderColor(theme.statusColorWarning);
      break;
    case oclero::qlementine::StatusBadge::Error:
      setCustomBorderColor(theme.statusColorError);
      break;
    default:
      setCustomBorderColor(theme.statusColorSuccess);
      break;
  }
  mStatusBadge->setBadge(badge);
  update();
}

bool NotificationWidget::disappearing() const
{
  return true;
}

void NotificationWidget::showAnimated()
{
  if (opacity() == 1.0)
    return;

  setupAlarm(mFadeTime);

  show();
  raise();
  mFadeAnim->setDirection(QAbstractAnimation::Forward);
  mFadeAnim->start();
  if (mAlarmSetup)
    mAutoCloseTimer.start();
}

void NotificationWidget::hideAnimated()
{
  if (mFadeAnim->direction() == QAbstractAnimation::Backward && mFadeAnim->state() == QAbstractAnimation::Running)
    return;

  if (mAlarmSetup)
    mAutoCloseTimer.stop();

  mFadeAnim->setStartValue(0.0);
  mFadeAnim->setEndValue(opacity());
  mFadeAnim->setDirection(QAbstractAnimation::Backward);

  connect(mFadeAnim, &QPropertyAnimation::finished, this, [this]() {
    emit dismissed(this);
    deleteLater();
  });

  mFadeAnim->start();
}

void NotificationWidget::minimize(bool minimize)
{
  mMinimized = minimize;
  toggleMinimized();
}

void NotificationWidget::toggleMinimized()
{
  if (!mBody)
    return;

  mBody->setExpanded(!mMinimized);
  mMinimized = !mMinimized;
}
