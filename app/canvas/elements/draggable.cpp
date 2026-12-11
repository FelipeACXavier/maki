#include "draggable.h"

#include <QBuffer>
#include <QDrag>
#include <QDropEvent>
#include <QGraphicsSceneMouseEvent>
#include <QStyle>
#include <QStyleOptionGraphicsItem>
#include <QUuid>

#include "app_configs.h"
#include "document/node_info.h"
#include "keys.h"
#include "style_helpers.h"

const qreal MAX_WIDTH = 60.0;
const qreal MAX_HEIGHT = 60.0;

DraggableItem::DraggableItem(const QString& instanceId, const QString& nodeId, std::shared_ptr<NodeConfig> nodeConfig, bool draggable, QGraphicsItem* parent)
    : NodeBase(instanceId.isEmpty() ? QUuid::createUuid().toString() : instanceId, nodeId, nodeConfig, parent)
    , mDraggable(draggable)
{
  setAcceptHoverEvents(true);
  setFlag(QGraphicsItem::ItemIsSelectable, true);

  QString nodeName = config()->type;
  if (config()->libraryType == Types::LibraryTypes::PIPELINE)
    for (const auto& prop : nodeConfig->properties)
      if (prop.id == ConfigKeys::NAME)
      {
        nodeName = prop.defaultValue.toStringValue();
        break;
      }

  qreal scaleFactor = computeScaleFactor();
  mScaledBounds = QRectF(0, 0, config()->body.width * scaleFactor, config()->body.height * scaleFactor);

  setLabel(nameFromNodeId(nodeName), Fonts::BaseSize);
}

DraggableItem::~DraggableItem()
{
}

int DraggableItem::type() const
{
  return Type;
}

QRectF DraggableItem::nodeRect() const
{
  return mScaledBounds;
}

void DraggableItem::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  Q_UNUSED(widget);

  oclero::qlementine::Theme theme;
  if (auto qlementinestyle = oclero::qlementine::appStyle())
    theme = qlementinestyle->theme();

  const auto background = theme.neutralColor;
  const auto textPen = QPen(Config::FOREGROUND, 1.0);
  const auto selectPen = QPen(Config::HIGHLIGHT, 2.0);

  painter->setRenderHint(QPainter::Antialiasing, true);
  painter->setPen(textPen);
  painter->setBrush(QBrush(background));

  const auto rect = nodeRect();

  if (config()->body.iconPath.isEmpty())
  {
    NodeBase::paintNode(rect, config()->body.backgroundColor, isSelected() ? selectPen : textPen, painter);
    return;
  }
  else if (config()->libraryType == Types::LibraryTypes::BEHAVIOUR || config()->libraryType == Types::LibraryTypes::VERIFICATION)
  {
    NodeBase::paintNode(rect, config()->body.backgroundColor, isSelected() ? selectPen : textPen, painter);
    paintSelectionOutline(painter, textPen, rect);
    return;
  }

  qreal iconSize = rect.width();
  if (config()->type != ConfigKeys::TASK_NODE)
  {
    // Scale the SVG independently
    iconSize = config()->libraryType == Types::LibraryTypes::STRUCTURAL ? rect.width() * 0.85 : rect.width() * 0.55;

    // Draw the outer ellipse
    painter->drawEllipse(rect.adjusted(Config::CONTENT_PADDING, Config::CONTENT_PADDING, -Config::CONTENT_PADDING, -Config::CONTENT_PADDING));
  }

  paintSvg(mRenderer, painter, rect.center(), iconSize, iconSize);
  NodeBase::paintLabel(painter, labelBoundingRect(), textPen);
}

QPainterPath DraggableItem::shape() const
{
  // Draggable nodes do not use the fancy renderer shape as that might make it very hard to click on the nodes
  // Thus, we force the geometric body
  return NodeBase::geometricBodyOutlinePath(nodeRect());
}

void DraggableItem::adjustWidth(int width)
{
  prepareGeometryChange();
  int centerX = (width - boundingRect().width()) / 2;
  setPos(centerX, pos().y());
  update();
}

Qt::DropAction DraggableItem::startDrag(QGraphicsSceneMouseEvent* event)
{
  QPixmap pixmap(nodeRect().size().toSize());
  pixmap.fill(Qt::transparent);

  {
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.setRenderHint(QPainter::TextAntialiasing, false);

    QStyleOptionGraphicsItem opt;
    opt.state = QStyle::State_Active;

    paint(&painter, &opt, nullptr);
  }

  NodeSaveInfo info(*config());
  info.setNodeId(nodeId());
  info.setIcon(nodeIcon());

  QByteArray data;
  QDataStream stream(&data, QIODevice::WriteOnly);
  stream << info;

  auto* mimeData = new QMimeData();
  mimeData->setData(Constants::TYPE_NODE, data);

  auto* drag = new QDrag(event->widget());
  drag->setMimeData(mimeData);
  drag->setPixmap(pixmap);
  drag->setHotSpot(pixmap.rect().center());

  return drag->exec(Qt::MoveAction, Qt::MoveAction);
}

void DraggableItem::handleClick(QGraphicsSceneMouseEvent* event)
{
  setSelected(true);
  update();
}

void DraggableItem::hoverEnterEvent(QGraphicsSceneHoverEvent* event)
{
  setCursor(mDraggable ? Qt::OpenHandCursor : Qt::PointingHandCursor);
}

void DraggableItem::hoverLeaveEvent(QGraphicsSceneHoverEvent* event)
{
  setCursor(Qt::ArrowCursor);
}

qreal DraggableItem::computeScaleFactor() const
{
  qreal widthScale = (config()->body.width > MAX_WIDTH) ? MAX_WIDTH / config()->body.width : 1.0;
  qreal heightScale = (config()->body.height > MAX_HEIGHT) ? MAX_HEIGHT / config()->body.height : 1.0;
  return qMin(widthScale, heightScale);  // Use the smallest scale to maintain aspect ratio
}
