#include "property_operator_node.h"

#include <QPainter>
#include <utility>

PropertyOperatorNode::PropertyOperatorNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                                           std::shared_ptr<NodeConfig> nodeConfig, QStringList operands, QGraphicsItem* parent)
    : VerificationNode(id, info, initialPosition, nodeConfig, parent)
    , mOperands(std::move(operands))
{
}

const QStringList& PropertyOperatorNode::operands() const
{
  return mOperands;
}

void PropertyOperatorNode::createPorts()
{
  for (const auto& operand : mOperands)
  {
    auto* port = new PortItem(Types::Port::IN, operand, false, this);
    port->setToolTip(operand);
    mPorts[{operand, Types::Port::IN}] = port;
  }
  mPorts[{Constants::MAIN_SUB_FLOW, Types::Port::OUT}] = new PortItem(Types::Port::OUT, this);
  layoutOperands();
}

void PropertyOperatorNode::layoutOperands()
{
  const auto rect = drawingRect(nodeRect());
  if (auto* output = getPort(Types::Port::OUT))
    output->setAnchorOverride(mapToScene(QPointF(rect.right() + PortItem::kGap + PortItem::kSize / 2, rect.center().y())));

  for (qsizetype i = 0; i < mOperands.size(); ++i)
    if (auto* port = getPort(Types::Port::IN, mOperands.at(i)))
      port->setAnchorOverride(
        mapToScene(QPointF(rect.left() - PortItem::kGap - PortItem::kSize / 2, rect.top() + rect.height() * (i + 1) / (mOperands.size() + 1))));
}

void PropertyOperatorNode::updateExtrasPosition(Config::NodeMove reason)
{
  layoutOperands();
  VerificationNode::updateExtrasPosition(reason);
}

void PropertyOperatorNode::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  VerificationNode::paint(painter, style, widget);
  // painter->save();
  // painter->setPen(Config::FOREGROUND);
  //
  // QFont font = painter->font();
  // font.setPixelSize(9);
  // painter->setFont(font);
  //
  // const auto rect = drawingRect(nodeRect());
  // for (qsizetype i = 0; i < mOperands.size(); ++i)
  // {
  //   const auto y = rect.top() + rect.height() * (i + 1) / (mOperands.size() + 1);
  //   painter->drawText(QRectF(rect.left() + 7, y - 9, rect.width() - 14, 18), Qt::AlignLeft | Qt::AlignVCenter, mOperands.at(i));
  // }
  // painter->restore();
}
