#pragma once

#include "property_operator_node.h"

class ImpliesNode : public PropertyOperatorNode
{
public:
  ImpliesNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
         std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent = nullptr);
};
