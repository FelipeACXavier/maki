#include "immediately_node.h"

ImmediatelyNode::ImmediatelyNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                       std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent)
    : PropertyOperatorNode(id, info, initialPosition, nodeConfig, {"operand"}, parent)
{
}
