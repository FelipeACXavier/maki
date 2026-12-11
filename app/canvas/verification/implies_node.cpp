#include "implies_node.h"

ImpliesNode::ImpliesNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                       std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent)
    : PropertyOperatorNode(id, info, initialPosition, nodeConfig, {"premise", "consequence"}, parent)
{
}
