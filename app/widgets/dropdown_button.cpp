#include "dropdown_button.h"

#include <QActionGroup>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOptionToolButton>

namespace maki
{
class MultiSelectMenu final : public QMenu
{
public:
  using QMenu::QMenu;

protected:
  void mouseReleaseEvent(QMouseEvent* event) override
  {
    if (event->button() == Qt::LeftButton)
    {
      auto* action = actionAt(event->pos());
      if (isMultiSelectAction(action))
      {
        // Trigger the action without invoking QMenu's default
        // mouse-release handling, which would close the menu.
        action->trigger();
        event->accept();
        return;
      }
    }

    QMenu::mouseReleaseEvent(event);
  }

  void keyPressEvent(QKeyEvent* event) override
  {
    if (event->key() == Qt::Key_Space || event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
    {
      auto* action = activeAction();
      if (isMultiSelectAction(action))
      {
        if (!event->isAutoRepeat())
          action->trigger();

        event->accept();
        return;
      }
    }

    QMenu::keyPressEvent(event);
  }

private:
  static bool isMultiSelectAction(const QAction* action)
  {
    return action && action->isEnabled() && action->isCheckable() && !action->menu();
  }
};

}  // namespace maki

DropDownButton::DropDownButton(QWidget* parent)
    : QToolButton(parent)
    , mHovered(false)
{
  auto menu = new maki::MultiSelectMenu(this);
  menu->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
  menu->setMinimumWidth(mWidth);

  setMenu(menu);
  setEnabled(true);
  setPopupMode(QToolButton::MenuButtonPopup);
  setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  setContextMenuPolicy(Qt::ContextMenuPolicy::CustomContextMenu);

  setCursor(Qt::PointingHandCursor);
}

void DropDownButton::addSeparator()
{
  menu()->addSeparator();
}

QAction* DropDownButton::addAction(const QString& text)
{
  return menu()->addAction(text);
}

QAction* DropDownButton::addAction(const QIcon& icon, const QString& text)
{
  return menu()->addAction(icon, text);
}

void DropDownButton::reset()
{
  menu()->clear();
}

QList<QAction*> DropDownButton::actions() const
{
  return menu()->actions();
}

QList<QAction*> DropDownButton::checkableActions() const
{
  QList<QAction*> toReturn = {};
  for (const auto& action : actions())
    if (action->isCheckable())
      toReturn.append(action);

  return toReturn;
}

QAction* DropDownButton::getAction(const QString& actionText) const
{
  for (const auto& action : actions())
    if (action->text() == actionText)
      return action;

  return nullptr;
}

void DropDownButton::setSize(int width, int height)
{
  mWidth = width;
  mHeight = height;
}

int DropDownButton::leadingContentWidth(const oclero::qlementine::Theme&) const
{
  return 0;
}

void DropDownButton::paintLeadingContent(QPainter&, const QRect&, const oclero::qlementine::Theme&)
{
}

QString DropDownButton::displayedText() const
{
  return text();
}

void DropDownButton::paintEvent(QPaintEvent* event)
{
  auto* qlementineStyle = oclero::qlementine::appStyle();
  if (!qlementineStyle)
  {
    QToolButton::paintEvent(event);
    return;
  }

  const auto theme = qlementineStyle->theme();

  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);

  const QRect r = rect().adjusted(theme.borderWidth, theme.borderWidth, -theme.borderWidth, -theme.borderWidth);

  QColor background = theme.backgroundColorMain2;
  if (underMouse() || isDown())
    background = theme.backgroundColorMain3;
  if (!isEnabled())
    background = theme.backgroundColorMain1;

  // Draw the main rectangle, which contains everything else
  painter.setPen(theme.borderColor);
  painter.setBrush(background);
  painter.drawRoundedRect(r, theme.borderRadius, theme.borderRadius);

  constexpr int arrowAreaWidth = 24;
  const int dividerX = r.right() - arrowAreaWidth;
  const int leadingWidth = leadingContentWidth(theme);
  const QRect leadingRect(r.left() + theme.spacing, r.top(), leadingWidth, r.height());

  paintLeadingContent(painter, leadingRect, theme);

  // Draw the label
  const int textLeft = r.left() + theme.spacing + leadingWidth + (leadingWidth > 0 ? theme.spacing : 0);
  const QRect textRect(textLeft, r.top(), dividerX - textLeft - theme.spacing, r.height());

  painter.setPen(isEnabled() ? theme.secondaryColor : theme.secondaryColorDisabled);
  painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, fontMetrics().elidedText(displayedText(), Qt::ElideRight, textRect.width()));

  // Draw the dividing line
  painter.setPen(theme.secondaryColorDisabled);
  painter.drawLine(dividerX, r.top() + theme.spacing, dividerX, r.bottom() - theme.spacing);

  // Draw the dropdown menu arrow
  const QPointF arrowCenter(dividerX + arrowAreaWidth / 2.0, r.center().y() + 1.0);
  QPolygonF arrow;
  arrow << QPointF(arrowCenter.x() - 4, arrowCenter.y() - 2) << QPointF(arrowCenter.x() + 4, arrowCenter.y() - 2)
        << QPointF(arrowCenter.x(), arrowCenter.y() + 3);

  painter.setPen(Qt::NoPen);
  painter.setBrush(isEnabled() ? theme.secondaryColor : theme.secondaryColorDisabled);

  painter.drawPolygon(arrow);
}
