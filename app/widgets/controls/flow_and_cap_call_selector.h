#pragma once

#include "capability_call_selector.h"

class FlowAndCapCallSelector : public CapabilityCallSelector
{
  Q_OBJECT
public:
  static FlowAndCapCallSelector* create(const QString& nodeId, QWidget* parent = nullptr);
  explicit FlowAndCapCallSelector(const QString& nodeId, QWidget* parent = nullptr);

  void buildLibraries(const QVector<std::shared_ptr<NodeSaveInfo>>& nodes) override;

private:
  void selectCapability(const QString& instanceId, const QString& capabilityType) override;
  void confirmSelection() override;
};
