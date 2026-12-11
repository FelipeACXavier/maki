#pragma once

#include "property_operator_node.h"

class OrNode : public PropertyOperatorNode
{
public:
  OrNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
         std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent = nullptr);
};
