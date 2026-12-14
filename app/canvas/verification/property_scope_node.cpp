#include "property_scope_node.h"

#include <QGraphicsSceneMouseEvent>
#include <QPainter>
#include <QScopedValueRollback>

#include "canvas/behaviour/sub_flow.h"
#include "document/node_info.h"

static const qreal SUB_FLOW_SPACING = 5.0;
static const qreal HORIZONTAL_SPACING = 30.0;
static const qreal SUB_FLOW_WIDTH = 400.0;
static const qreal SUB_FLOW_HEIGHT = 220.0;
static const qreal SUB_FLOW_TOP_LEFT_PADDING = 5.0;
static const int ICON_WIDTH = 50;

const QString PropertyScopeNode::BODY_OPERAND = "body";

PropertyScopeNode::PropertyScopeNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                                     std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent)
    : VerificationNode(id, info, initialPosition, nodeConfig, parent)
{
  setAcceptDrops(false);
  mSubFlow = new SubFlow(Constants::MAIN_SUB_FLOW, this);
  mSubFlow->setCollapsed(true);
  mSubFlow->setTitle(config()->type.section("::", -1));
  mSubFlow->setTitlePosition(Config::ControlPosition::Top, ICON_WIDTH + SUB_FLOW_TOP_LEFT_PADDING, (ICON_WIDTH / 2));
}

VoidResult PropertyScopeNode::start()
{
  RETURN_ON_FAILURE(VerificationNode::start());
  toggleCollapsed(mSubFlow, false);
  return VoidResult();
}

void PropertyScopeNode::updatePosition(const QPointF& position, Config::NodeMove reason)
{
  VerificationNode::updatePosition(position, reason);
  mStorage->setPosition(pos() + collapsedCenterOffset());
}

QPointF PropertyScopeNode::collapsedCenterOffset() const
{
  const auto body = NodeItem::nodeRect();
  const auto rect = drawingRect(body);
  const auto labelHeight = labelBoundingRect().height();
  return body.united(QRectF(rect.left() - 8, rect.bottom(), rect.width() + 16, labelHeight)).center();
}

bool PropertyScopeNode::isCollapsed() const
{
  return mSubFlow->isCollapsed();
}

SubFlow* PropertyScopeNode::subFlow() const
{
  return mSubFlow;
}

void PropertyScopeNode::createPorts()
{
  // auto* body = new PortItem(Types::Port::IN, BODY_OPERAND, false, this);
  // body->setToolTip("Expression result");

  // mPorts[{Constants::MAIN_SUB_FLOW, port.type}] = new PortItem(port.type, Constants::MAIN_SUB_FLOW, true, this);
  // mPorts[{BODY_OPERAND, Types::Port::IN}] = body;
  // mPorts[{Constants::MAIN_SUB_FLOW, Types::Port::OUT}] = new PortItem(Types::Port::OUT, this);
  mPorts[{Constants::MAIN_SUB_FLOW, Types::Port::IN}] = new PortItem(Types::Port::IN, Constants::MAIN_SUB_FLOW, true, this);
  mPorts[{Constants::MAIN_SUB_FLOW, Types::Port::OUT}] = new PortItem(Types::Port::OUT, Constants::MAIN_SUB_FLOW, true, this);

  layoutSubFlow();
}

QRectF PropertyScopeNode::extraBoundingRect() const
{
  const auto flow = subFlow();
  if (!flow || flow->isCollapsed())
    return NodeBase::extraBoundingRect();

  return mapRectFromItem(flow, flow->boundingRect());
}

QRectF PropertyScopeNode::sceneAlignRect() const
{
  const auto flow = subFlow();
  if (!flow || flow->isCollapsed())
    return NodeItem::sceneAlignRect();

  return flow->sceneBoundingRect();
}

QRectF PropertyScopeNode::nodeRect() const
{
  const auto flow = subFlow();
  if (!flow || flow->isCollapsed())
    return NodeItem::nodeRect();

  return QRectF(QPointF(0, 0), QSizeF{ICON_WIDTH, ICON_WIDTH});
}

QPainterPath PropertyScopeNode::shape() const
{
  return NodeBase::nodeShape(nodeRect());
}

void PropertyScopeNode::updateExtrasPosition(Config::NodeMove reason)
{
  layoutSubFlow();
  VerificationNode::updateExtrasPosition(reason);
}

void PropertyScopeNode::childPositionUpdated(NodeItem* child)
{
  if (!child)
    return;

  layoutSubFlow();
}

bool PropertyScopeNode::constrainChildren() const
{
  return false;
}

QPointF PropertyScopeNode::constrainChildPosition(const NodeItem* child, const QPointF& proposedPosition) const
{
  if (!child || !subFlow())
    return proposedPosition;

  const QRectF allowed = subFlow()->sceneBoundingRect().adjusted(HORIZONTAL_SPACING, ICON_WIDTH + 10, -HORIZONTAL_SPACING, -SUB_FLOW_SPACING);

  const QRectF childSceneRect = child->sceneBoundingRect();
  const QPointF offset = childSceneRect.topLeft() - child->pos();

  QPointF result = proposedPosition;

  // Left/top fixed; right/bottom remain free so SubFlow can expand.
  result.setX(qMax(result.x(), allowed.left() - offset.x()));
  result.setY(qMax(result.y(), allowed.top() - offset.y()));

  return result;
}

QRectF PropertyScopeNode::childAreaSceneRect(const QString& subflow) const
{
  if (auto* flow = subFlow())
    return flow->sceneBoundingRect();

  return VerificationNode::childAreaSceneRect(subflow);
}

void PropertyScopeNode::addChild(NodeItem* node, std::shared_ptr<NodeSaveInfo> info)
{
  NodeItem::addChild(node, info);
  layoutSubFlow();
}

void PropertyScopeNode::childRemoved(NodeItem* child)
{
  NodeItem::childRemoved(child);
  layoutSubFlow();
}

void PropertyScopeNode::layoutSubFlow()
{
  auto* flow = subFlow();
  if (!flow || mLayingOut)
    return;
  QScopedValueRollback<bool> guard(mLayingOut, true);

  if (flow->isCollapsed())
  {
    layoutSubFlowMarkers();
    return;
  }

  const QRectF scopeRect = sceneNodeRect();
  const QRectF previousRect = sceneAlignRect();

  // Keep the scope icon inside the top-left of the subflow.
  const QPointF topLeft(scopeRect.left() - SUB_FLOW_TOP_LEFT_PADDING, scopeRect.top() - SUB_FLOW_TOP_LEFT_PADDING);

  QRectF sceneRect(topLeft, QSizeF(SUB_FLOW_WIDTH, SUB_FLOW_HEIGHT));

  QRectF childrenRect;
  bool first = true;

  for (auto* child : children())
  {
    if (!child)
      continue;

    const QRectF childRect = child->sceneBoundingRect();
    if (first)
    {
      childrenRect = childRect;
      first = false;
    }
    else
    {
      childrenRect = childrenRect.united(childRect);
    }
  }

  if (!first)
  {
    childrenRect.adjust(-HORIZONTAL_SPACING, -SUB_FLOW_SPACING, HORIZONTAL_SPACING, SUB_FLOW_SPACING);

    // Keep top-left fixed and grow only right/down.
    sceneRect.setRight(qMax(sceneRect.right(), childrenRect.right()));
    sceneRect.setBottom(qMax(sceneRect.bottom(), childrenRect.bottom()));
  }

  const QRectF localRect = mapRectFromScene(sceneRect);

  const bool changed = flow->boundingRect() != localRect;
  if (changed)
  {
    prepareGeometryChange();
    flow->setRect(localRect);

    if (auto parent = parentNode())
      parent->childPositionUpdated(this);
  }

  layoutSubFlowMarkers();
  mStorage->setPosition(pos() + collapsedCenterOffset());

  if (geometryChanged && changed)
    geometryChanged(this, previousRect);
}

void PropertyScopeNode::layoutSubFlowMarkers()
{
  auto* flow = subFlow();
  if (!flow)
    return;

  // auto* body = getPort(Types::Port::IN, BODY_OPERAND);
  auto* body = getPort(Types::Port::IN);
  auto* output = getPort(Types::Port::OUT);
  if (!body || !output)
    return;

  if (flow->isCollapsed())
  {
    for (auto* port : mPorts)
      if (port)
        port->clearAnchorOverride();

    return;
  }

  const auto rect = flow->boundingRect();
  const auto y = rect.center().y();
  // body->setAnchorOverride(flow->mapToScene(QPointF(rect.right() - 14, y)));
  body->setAnchorOverride(flow->mapToScene(QPointF(rect.left() - 5, y)));
  output->setAnchorOverride(flow->mapToScene(QPointF(rect.right() + 5, y)));
}

void PropertyScopeNode::toggleCollapsed(SubFlow* flow, bool collapsed)
{
  if (!flow)
    return;

  if (flow->isCollapsed() == collapsed)
    return;

  for (auto* port : mPorts)
    if (port)
      port->setMarker(!collapsed);

  const auto previousRect = sceneAlignRect();

  prepareGeometryChange();
  flow->setCollapsed(collapsed);
  setAcceptDrops(!collapsed);

  // If collapsed, then they should not be visible
  std::function<void(NodeItem*, bool)> applyVisibility = [&](NodeItem* parent, bool visible) {
    for (auto* child : parent->children())
    {
      if (!child)
        continue;

      child->setVisible(visible);
      const auto* scope = dynamic_cast<PropertyScopeNode*>(child);
      applyVisibility(child, visible && (!scope || !scope->isCollapsed()));
    }
  };
  applyVisibility(this, !collapsed && isVisible());

  layoutSubFlow();
  mStorage->setPosition(pos() + collapsedCenterOffset());

  if (subflowCollapsed)
    subflowCollapsed(this, flow->id(), collapsed);

  // The layout does not trigger when toggling since the rect never really changes
  // So we should trigger it here
  if (geometryChanged)
    geometryChanged(this, previousRect);
}

void PropertyScopeNode::mouseDoubleClickEvent(QGraphicsSceneMouseEvent* event)
{
  if (event->button() != Qt::LeftButton)
  {
    NodeItem::mouseDoubleClickEvent(event);
    return;
  }

  auto flow = subFlow();
  if (!flow)
  {
    NodeItem::mouseDoubleClickEvent(event);
    return;
  }

  toggleCollapsed(flow, !flow->isCollapsed());

  event->accept();
  return;
}

QVariant PropertyScopeNode::itemChange(GraphicsItemChange change, const QVariant& value)
{
  if (change == QGraphicsItem::ItemSelectedHasChanged)
  {
    if (auto* flow = subFlow(); flow && !flow->isCollapsed())
    {
      flow->setHighlight(value.toBool());
      flow->update();
    }
  }

  return VerificationNode::itemChange(change, value);
}

void PropertyScopeNode::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  if (!subFlow() || subFlow()->isCollapsed())
  {
    VerificationNode::paint(painter, style, widget);
    return;
  }

  Q_UNUSED(style);
  Q_UNUSED(widget);

  auto color = getProperty("color");
  const QColor background = color ? QColor::fromString(color->getvalue()->toStringValue()) : config()->body.backgroundColor;
  const QPen pen = isSelected() ? QPen(Config::HIGHLIGHT, 3.0 / baseScale()) : QPen(Config::FOREGROUND, 1.0 / baseScale());

  painter->setPen(pen);
  painter->setBrush(background);
  painter->setRenderHint(QPainter::Antialiasing, false);

  // Keep the icon exactly where the actual PropertyScopeNode is.
  paintNodeBody(nodeRect(), painter);

  const QRectF flowRect = mapRectFromItem(subFlow(), subFlow()->boundingRect());
  const auto rect = QRectF(flowRect.left() - 8, flowRect.bottom() + 2, flowRect.width() + 2 * 8, 40);
  paintLabel(painter, rect, pen);
}
