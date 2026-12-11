#include "between_node.h"

BetweenNode::BetweenNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                       std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent)
    : PropertyOperatorNode(id, info, initialPosition, nodeConfig, {"start", "end", "condition"}, parent)
{
}
