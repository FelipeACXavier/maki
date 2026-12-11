#pragma once

#include <QStringList>

#include "verification_node.h"

class PropertyOperatorNode : public VerificationNode
{
public:
  PropertyOperatorNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition,
                       std::shared_ptr<NodeConfig> nodeConfig, QStringList operands, QGraphicsItem* parent = nullptr);

  const QStringList& operands() const;

protected:
  void createPorts() override;
  void updateExtrasPosition(Config::NodeMove reason) override;
  void paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget) override;

private:
  void layoutOperands();
  const QStringList mOperands;
};
