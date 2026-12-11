#pragma once

#include "property_operator_node.h"

class ImmediatelyNode : public PropertyOperatorNode
{
public:
  ImmediatelyNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
         std::shared_ptr<NodeConfig> nodeConfig, QGraphicsItem* parent = nullptr);
};
