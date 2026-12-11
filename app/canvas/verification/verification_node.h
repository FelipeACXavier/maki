#pragma once

#include "canvas/elements/node.h"

/**
 * @brief Base class for verification flow nodes.
 */
class VerificationNode : public NodeItem
{
public:
  VerificationNode(const QString& id, std::shared_ptr<NodeSaveInfo> info, const QPointF& initialPosition, std::shared_ptr<NodeConfig> nodeConfig,
                   QGraphicsItem* parent = nullptr);

protected:
  void initializeNodeSize() override;
  void updateExtrasPosition(Config::NodeMove reason) override;

  virtual void paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget) override;
};
