#include "verification_node.h"

#include "document/node_info.h"

VerificationNode::VerificationNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                                   std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent)
    : NodeItem(id, info, initialPosition, nodeConfig, parent)
{
}

void VerificationNode::initializeNodeSize()
{
  if (mSize.width() <= 0 || mSize.height() <= 0)
    mSize = QSizeF(config()->body.width, config()->body.height);

  mStorage->setSize(mSize);
}

void VerificationNode::updateExtrasPosition(Config::NodeMove reason)
{
  for (auto* port : mPorts)
    if (port)
      port->refreshPosition();

  NodeItem::updateExtrasPosition(reason);
}

void VerificationNode::paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget)
{
  paintDefaultNode(painter, style, widget);
}
