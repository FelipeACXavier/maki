#include "unless_node.h"

UnlessNode::UnlessNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                       std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent)
    : PropertyOperatorNode(id, info, initialPosition, nodeConfig, {"condition", "unless"}, parent)
{
}
