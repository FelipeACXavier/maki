#pragma once

#include "property_operator_node.h"

class IfNode : public PropertyOperatorNode
{
public:
  IfNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
         std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent = nullptr);
};
