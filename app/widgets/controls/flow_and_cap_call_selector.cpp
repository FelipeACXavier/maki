#include "flow_and_cap_call_selector.h"

#include <QVBoxLayout>
#include <oclero/qlementine/widgets/Label.hpp>

#include "config_table.h"
#include "document/save_info.h"
#include "keys.h"
#include "logging.h"
#include "mission_parameter.h"
#include "widgets/frame.h"
#include "widgets/library_container.h"
#include "widgets/widget_factory.h"

FlowAndCapCallSelector* FlowAndCapCallSelector::create(const QString& nodeId, QWidget* parent)
{
  return new FlowAndCapCallSelector(nodeId, parent);
}

FlowAndCapCallSelector::FlowAndCapCallSelector(const QString& nodeId, QWidget* parent)
    : CapabilityCallSelector(nodeId, parent)
{
}

void FlowAndCapCallSelector::buildLibraries(const QVector<std::shared_ptr<NodeSaveInfo>>& nodes)
{
  bool nodeAdded = false;
  for (const auto& node : nodes)
  {
    if (!node)
      continue;

    LOG_DEBUG("Adding {} ({}) to library selection", node->getnodeId(), node->getid());
    const auto nodeConfig = ConfigurationTable::instance().get(node->getnodeId());
    if (!nodeConfig)
      continue;

    if (nodeConfig->libraryType != Types::LibraryTypes::STRUCTURAL)
      continue;

    const auto flows = SaveInfo::instance().getFlowsFromNode(node->getid());
    const auto events = SaveInfo::instance().getEventsOfTypeFromNode(node->getid(), {Types::CallType::TRIGGER, Types::CallType::ABORT, Types::CallType::IN});
    if (events.isEmpty() && flows.isEmpty())
      continue;

    const auto libId = libraryFromId(node->getnodeId());
    LibraryContainer* library = getLibrary(libId);
    library->addNode(node->getnodeId(), nodeConfig, node->getid());
    nodeAdded = true;
  }

  if (!nodeAdded)
  {
    // Just write a message that there are no capabilites available
    auto emptyLabel = new oclero::qlementine::Label(tr("There are no capabilities available or the ones available cannot be called."), mContent);
    emptyLabel->setAlignment(Qt::AlignVCenter | Qt::AlignCenter);
    emptyLabel->setRole(oclero::qlementine::TextRole::H3);
    emptyLabel->setWordWrap(true);

    // Center vertically
    if (auto* vlayout = qobject_cast<QVBoxLayout*>(mContent->layout()); vlayout)
    {
      vlayout->addStretch();
      vlayout->addWidget(emptyLabel);
    }
  }

  qobject_cast<QVBoxLayout*>(mContent->layout())->addStretch();
}

void FlowAndCapCallSelector::selectCapability(const QString& instanceId, const QString& capabilityType)
{
  const auto cap = ConfigurationTable::instance().get(capabilityType);
  if (!cap)
  {
    LOG_DEBUG("Could not find configuration for type: {}", capabilityType);
    return;
  }

  const auto info = SaveInfo::instance().getNodeWithId(instanceId);
  if (!info)
  {
    LOG_DEBUG("Could not find node with id: {}", instanceId);
    return;
  }

  disconnect(mEventCombo, &maki::SelectorWidget::valueChanged, this, nullptr);
  mEventCombo->widget()->clear();

  QVector<PFlowSaveInfo> allEvents;
  allEvents << SaveInfo::instance().getEventsOfTypeFromNode(instanceId, {Types::CallType::TRIGGER, Types::CallType::ABORT, Types::CallType::IN});
  allEvents << SaveInfo::instance().getFlowsFromNode(instanceId);

  for (const auto& event : allEvents)
    if (!event->getid().isEmpty())
      mEventCombo->addItem(event->getname(), event->getid());

  connect(mEventCombo, &maki::SelectorWidget::valueChanged, this, [this](const QString& text) { emit eventSelected(text); });

  const auto enoughEvents = mEventCombo->widget()->count() > 0;
  // An empty event list should not allow confirmation.
  mConfirmButton->setEnabled(enoughEvents);
  updateTab(1);

  mSelectedCapability = info;
  mCapabilityLabel->setText(nameFromNodeId(capabilityType));

  if (enoughEvents)
    mEventCombo->setFocus();
}

void FlowAndCapCallSelector::confirmSelection()
{
  const auto nodeInfo = SaveInfo::instance().getNodeWithId(mNodeId);
  if (!nodeInfo)
  {
    LOG_DEBUG("No node available");
    return;
  }

  if (!mSelectedCapability)
  {
    LOG_DEBUG("No capability selected");
    return;
  }

  const QString eventName = mEventCombo->getValue();
  const QString eventId = mEventCombo->getData().toString();
  if (eventName.isEmpty() || eventId.isEmpty())
  {
    LOG_DEBUG("Selected event has empty identifier");
    return;
  }

  const auto* current = nodeInfo->getProperty(ConfigKeys::CAPABILITY);
  auto valueRecord = maki::parameterRecord(current);
  setRecordValue(valueRecord, ConfigKeys::COMPONENT, *maki::asValue(mSelectedCapability->getProperty(ConfigKeys::NAME)->getvalue()));

  const auto event = SaveInfo::instance().getEventFromNode(mSelectedCapability->getid(), eventName);
  setRecordValue(valueRecord, ConfigKeys::ARGUMENTS, maki::Value::createList(event ? event->defaultArguments() : maki::ListValue{}));

  LOG_DEBUG("Confirming with node: {} and event: {}", mSelectedCapability->getnodeId(), eventName);
  if (mSelectedCapability->getnodeId() == ConfigKeys::TASK_NODE)
  {
    setRecordValue(valueRecord, ConfigKeys::FLOW, maki::Value::createString(eventName));
    setRecordValue(valueRecord, ConfigKeys::EVENT, maki::Value::createString(Constants::EMPTY_COMBO));
  }
  else
  {
    setRecordValue(valueRecord, ConfigKeys::FLOW, maki::Value::createString(Constants::EMPTY_COMBO));
    setRecordValue(valueRecord, ConfigKeys::EVENT, maki::Value::createString(eventName));
  }

  setRecordValue(valueRecord, ConfigKeys::COMPONENT_ID, maki::Value::createString(mSelectedCapability->getid()));
  setRecordValue(valueRecord, ConfigKeys::COMPONENT_TYPE, maki::Value::createString(mSelectedCapability->getnodeId()));
  setRecordValue(valueRecord, ConfigKeys::CALL_ID, maki::Value::createString(eventId));
  nodeInfo->setProperty(ConfigKeys::CAPABILITY, maki::Value::createRecord(valueRecord));

  emit accepted({});
  emit dismissed();
}
