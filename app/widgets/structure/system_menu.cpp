#include "system_menu.h"

#include <QHeaderView>
#include <QInputDialog>
#include <QMenu>

#include "app_configs.h"
#include "config_table.h"
#include "document/save_info.h"
#include "keys.h"
#include "logging.h"
#include "style_helpers.h"

static const int ICON_COLUMN = 0;
static const int NAME_COLUMN = 0;
static const int TYPE_COLUMN = 1;

static const int ID_DATA = 0;
static const int TYPE_DATA = 1;
static const int CANVAS_DATA = 2;

static const QString PIPELINE_ROOT = "pipeline_root_id";
static constexpr int MIN_COLUMN_WIDTH = 75;

SystemMenu::SystemMenu(QWidget* parent)
    : QTreeWidget(parent)
{
  setContextMenuPolicy(Qt::CustomContextMenu);

  setColumnCount(2);
  setIndentation(15);
  setExpandsOnDoubleClick(false);
  setHeaderLabels({tr("Name"), tr("Type")});

  header()->setMinimumSectionSize(MIN_COLUMN_WIDTH);
  header()->setStretchLastSection(false);
  header()->setAlternatingRowColors(true);

  header()->setSectionResizeMode(NAME_COLUMN, QHeaderView::Interactive);
  header()->setSectionResizeMode(TYPE_COLUMN, QHeaderView::Interactive);

  setColumnWidth(NAME_COLUMN, 220);

  header()->setTextElideMode(Qt::ElideRight);
  header()->setSectionsMovable(false);

  setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

  connect(this, &QTreeWidget::customContextMenuRequested, this, &SystemMenu::showContextMenu);
  connect(this, &QTreeWidget::itemDoubleClicked, this, &SystemMenu::onItemClicked);
  connect(header(), &QHeaderView::sectionResized, this, [this](int logicalIndex, int /*oldSize*/, int newSize) {
    if (logicalIndex != NAME_COLUMN && logicalIndex != TYPE_COLUMN)
      return;

    resizeColumns(logicalIndex, newSize);
  });
}

VoidResult SystemMenu::start()
{
  mDocumentSubscription = SaveInfo::instance().subscribe([this](const DocumentEvent& event) {
    LOG_DEBUG("Event received: {}", maki::toString(event.type));
    switch (event.type)
    {
      case DocumentEvent::Type::DocumentReset:
      {
        clear();
      }
      case DocumentEvent::Type::DocumentReplaced:
      {
        // First clear
        clear();
        const auto& document = SaveInfo::instance();
        for (const auto& node : document.getnodes())
        {
          onNodeAdded(Config::MAIN_CANVAS, node->getid(), Types::LibraryTypes::STRUCTURAL);
          for (const auto& child : node->getchildren())
            onNodeAdded(Config::MAIN_CANVAS, child->getid(), Types::LibraryTypes::STRUCTURAL);

          for (const auto& flow : node->getflows())
          {
            onFlowAdded(flow->getid(), node->getid());
            for (const auto& child : flow->getnodes())
              onNodeAdded(flow->getid(), child->getid(), Types::LibraryTypes::BEHAVIOUR);
          }

          for (const auto& property : node->getverificationproperties())
          {
            onFlowAdded(property->getid(), node->getid());
            for (const auto& child : property->getnodes())
              onNodeAdded(property->getid(), child->getid(), Types::LibraryTypes::VERIFICATION);
          }
        }

        for (const auto& pipeline : document.pipelines())
        {
          onPipelineAdded(pipeline->getid(), pipeline->getname());
          for (const auto& node : pipeline->getnodes())
            onNodeAdded(pipeline->getid(), node->getid(), Types::LibraryTypes::PIPELINE);
        }
      }
      case DocumentEvent::Type::NodeAdded:
      {
        const auto* data = std::get_if<NodeEvent>(&event.data);
        if (!data)
          return;

        if (const auto config = ConfigurationTable::instance().get(data->nodeType))
          LOG_WARN_ON_FAILURE(onNodeAdded(data->ownerFlowId, data->id, config->libraryType));

        break;
      }
      case DocumentEvent::Type::NodeRemoved:
      {
        const auto* data = std::get_if<NodeEvent>(&event.data);
        if (!data)
          return;

        auto ret = onNodeRemoved(data->ownerFlowId, data->id, data->parentId);
        if (!ret.IsSuccess())
          LOG_DEBUG(ret.ErrorMessage());
        break;
      }
      case DocumentEvent::Type::NodeModified:
      {
        const auto* data = std::get_if<NodeEvent>(&event.data);
        if (!data)
          return;

        onNodeModified(data->ownerFlowId, data->id);
        break;
      }
      case DocumentEvent::Type::FlowAdded:
      {
        const auto* data = std::get_if<FlowEvent>(&event.data);
        if (!data)
          return;

        LOG_WARN_ON_FAILURE(onFlowAdded(data->id, data->ownerNodeId));
        break;
      }
      case DocumentEvent::Type::FlowRemoved:
      {
        const auto* data = std::get_if<FlowEvent>(&event.data);
        if (!data)
          return;

        LOG_WARN_ON_FAILURE(onFlowRemoved(data->id, data->ownerNodeId));
        break;
      }
      case DocumentEvent::Type::PipelineAdded:
      {
        const auto* data = std::get_if<PipelineEvent>(&event.data);
        if (!data)
          return;

        LOG_WARN_ON_FAILURE(onPipelineAdded(data->id, data->name));
        break;
      }
      case DocumentEvent::Type::PipelineRemoved:
      {
        const auto* data = std::get_if<PipelineEvent>(&event.data);
        if (!data)
          return;

        LOG_WARN_ON_FAILURE(onPipelineRemoved(data->id));
        break;
      }
      default:
        break;
    }
  });
  return VoidResult();
}

VoidResult SystemMenu::onNodeAdded(const QString& flowId, const QString& nodeId, const Types::LibraryTypes canvasType)
{
  const auto nodeInfo = SaveInfo::instance().getNodeWithId(nodeId);
  if (!nodeInfo)
    return VoidResult::Failed("Could not find node: {}", nodeId);

  LOG_TRACE("Node added to system menu: {} ({}) - Flow: {}", nodeInfo->getid(), nodeInfo->getnodeId(), flowId);
  const auto* exists = getItemById(nodeInfo->getid());
  if (exists)
    return VoidResult();

  // Check if we are adding a structural node
  if (flowId == Config::MAIN_CANVAS)
  {
    const auto parentId = nodeInfo->getparentId();
    if (parentId.isEmpty())
    {
      LOG_TRACE("{} is a root node", nodeInfo->getnodeId());
      auto result = addRootNode(nodeInfo);
      return result;
    }

    auto result = addLeafNode(nodeInfo);
    return result;
  }

  auto parent = getItemById(flowId);
  if (parent == nullptr)
    return VoidResult::Failed("Could not add node: {}. Could not find parent flow: {}", nodeInfo->getid(), flowId);

  Roles nodeRole;
  switch (canvasType)
  {
    case Types::LibraryTypes::PIPELINE:
      nodeRole = Roles::PipelineRole;
      break;
    case Types::LibraryTypes::VERIFICATION:
      nodeRole = Roles::VerificationPropertyNode;
      break;
    case Types::LibraryTypes::BEHAVIOUR:
    default:
      nodeRole = Roles::NodeRole;
      break;
  }

  QTreeWidgetItem* newNode = new QTreeWidgetItem(parent);
  populateItem(newNode, QIcon(":/icons/flow_block.svg"), nodeInfo->getNodeName(), nodeInfo->getnodeId(), nodeInfo->getid(), nodeRole, flowId);

  return VoidResult();
}

VoidResult SystemMenu::onNodeRemoved(const QString& flowId, const QString& nodeId, const QString& parentId)
{
  LOG_TRACE("Node removed: {} ({})", nodeId, flowId);
  if (flowId == Config::MAIN_CANVAS)
  {
    auto* item = getItemById(nodeId);
    if (!item)
      return VoidResult::Failed("Node is not in the tree");

    if (parentId.isEmpty())
    {
      takeTopLevelItem(indexOfTopLevelItem(item));
      delete item;
      return VoidResult();
    }

    auto* group = item->parent();
    if (!group)
      return VoidResult::Failed("Node has no parent group");

    group->removeChild(item);
    delete item;

    removeGroupIfEmpty(group);
  }
  else
  {
    auto* flow = getItemById(flowId);
    if (!flow)
      return VoidResult::Failed("Flow is not in the tree");

    auto* component = getItemById(nodeId);
    if (!component)
      return VoidResult::Failed("The node is not in the tree");

    const auto role = (Roles)component->data(TYPE_DATA, Qt::UserRole).toInt();
    if (!isNodeType(role))
      return VoidResult::Failed("Item is in the tree but it is not a node");

    flow->removeChild(component);
    delete component;
  }

  return VoidResult();
}

VoidResult SystemMenu::onNodeModified(const QString& flowId, const QString& nodeId)
{
  auto item = getItemById(nodeId);
  if (!item)
    return VoidResult::Failed("Modified item is not in the tree");

  const auto nodeInfo = SaveInfo::instance().getNodeWithId(nodeId);
  if (!nodeInfo)
    return VoidResult::Failed("Could not find node with id: {}", nodeId);

  const auto role = (Roles)item->data(TYPE_DATA, Qt::UserRole).toInt();
  if (!isNodeType(role))
    return VoidResult::Failed("Item is in the tree but it is not a node");

  populateItem(item, item->icon(ICON_COLUMN), nodeInfo->getNodeName(), nodeInfo->getnodeId(), nodeInfo->getid(), Roles::NodeRole);

  return VoidResult();
}

VoidResult SystemMenu::onFlowAdded(const QString& flowId, const QString& nodeId)
{
  if (const auto flow = SaveInfo::instance().getFlowWithId(flowId); flow)
  {
    if (!flow->getmodifiable())
      return VoidResult();

    const auto* exists = getItemById(flow->getid());
    if (exists)
      return VoidResult();

    LOG_TRACE("Adding flow: {} ({}) to {}", flow->getname(), flow->getid(), nodeId);

    auto parent = getOrCreateChildGroup(nodeId, Roles::Flows);
    if (!parent)
      return VoidResult::Failed("Tried to add flow with no parent node");

    QTreeWidgetItem* newFlow = new QTreeWidgetItem(parent);

    // Assign the tree information
    populateItem(newFlow, QIcon(":/icons/flow.svg"), flow->getname(), tr("Flow"), flow->getid(), Roles::FlowRole, flow->getid());

    for (const auto& component : flow->getnodes())
    {
      if (const auto& node = std::dynamic_pointer_cast<NodeSaveInfo>(component); node)
      {
        auto nodeName = node->getNodeName();
        QTreeWidgetItem* newComponent = new QTreeWidgetItem(newFlow);
        populateItem(newComponent, QIcon(":/icons/flow_block.svg"), nodeName, component->getnodeId(), component->getid(), Roles::NodeRole, flow->getid());
      }
    }
  }
  else if (const auto property = SaveInfo::instance().getVerificationPropertyWithId(flowId); property)
  {
    if (!property->getmodifiable())
      return VoidResult();

    const auto* exists = getItemById(property->getid());
    if (exists)
      return VoidResult();

    LOG_TRACE("Adding property: {} ({}) to {}", property->getname(), property->getid(), nodeId);

    auto parent = getOrCreateChildGroup(nodeId, Roles::VerificationProperty);
    if (!parent)
      return VoidResult::Failed("Tried to add property with no parent node");

    QTreeWidgetItem* newProperty = new QTreeWidgetItem(parent);

    // Assign the tree information
    populateItem(newProperty, QIcon(":/icons/accept.svg"), property->getname(), tr("Property"), property->getid(), Roles::VerificationPropertyRole,
                 property->getid());

    for (const auto& component : property->getnodes())
    {
      if (const auto& node = std::dynamic_pointer_cast<NodeSaveInfo>(component); node)
      {
        auto nodeName = node->getNodeName();
        QTreeWidgetItem* newComponent = new QTreeWidgetItem(newProperty);
        populateItem(newComponent, QIcon(":/icons/check.svg"), nodeName, component->getnodeId(), component->getid(), Roles::VerificationPropertyNode,
                     property->getid());
      }
    }
  }

  return VoidResult();
}

void collectTreeItems(QTreeWidgetItem* item, QSet<QTreeWidgetItem*>& out)
{
  if (!item)
    return;

  out.insert(item);
  for (int i = 0; i < item->childCount(); ++i)
    collectTreeItems(item->child(i), out);
}

VoidResult SystemMenu::onFlowRemoved(const QString& flowId, const QString& nodeId)
{
  const auto* nodeItem = getItemById(nodeId);
  if (!nodeItem)
    return VoidResult();

  auto* flowItem = getItemById(flowId);
  if (!flowItem)
    return VoidResult();

  auto* group = flowItem->parent();
  if (group)
    group->removeChild(flowItem);

  delete flowItem;
  removeGroupIfEmpty(group);

  return VoidResult();
}

VoidResult SystemMenu::onPipelineAdded(const QString& pipelineId, const QString& pipelineName)
{
  if (pipelineId.isEmpty() || pipelineName.isEmpty())
    return VoidResult::Failed("No pipeline info provided");

  auto existing = getItemById(pipelineId);
  if (existing)
  {
    existing->setText(NAME_COLUMN, pipelineName);
    return VoidResult();
  }

  LOG_TRACE("Pipeline added to system menu: {} - {}", pipelineId, pipelineName);

  auto* pipelineRoot = getOrCreateGroup(PIPELINE_ROOT, Roles::PipelineRoot, nullptr);
  if (!pipelineRoot)
    return VoidResult::Failed("Could not create pipeline root");

  auto* item = new QTreeWidgetItem(pipelineRoot);
  populateItem(item, QIcon(":/icons/pipeline_item.svg"), pipelineName, "Pipeline", pipelineId, Roles::Pipeline);

  return VoidResult();
}

VoidResult SystemMenu::onPipelineRemoved(const QString& pipelineId)
{
  LOG_TRACE("Pipeline removed from system menu: {}", pipelineId);

  auto pipelineRoot = getItemById(PIPELINE_ROOT);
  if (pipelineRoot == nullptr)
    return VoidResult();

  auto pipelineItem = getItemById(pipelineId);
  if (pipelineItem == nullptr)
    return VoidResult();

  pipelineRoot->removeChild(pipelineItem);

  removeGroupIfEmpty(pipelineRoot);

  return VoidResult();
}

void SystemMenu::populateItem(QTreeWidgetItem* item, const QIcon& icon, const QString& name, const QString& type, const QString& data, const Roles role,
                              const QString& canvas)
{
  item->setIcon(ICON_COLUMN, icon);
  item->setText(NAME_COLUMN, name);
  item->setText(TYPE_COLUMN, type);
  item->setData(ID_DATA, Qt::UserRole, data);  // Not shown to user
  item->setData(TYPE_DATA, Qt::UserRole, role);
  if (!canvas.isEmpty())
    item->setData(CANVAS_DATA, Qt::UserRole, canvas);
}

void SystemMenu::populateTaskItem(QTreeWidgetItem* item, const QString& nodeId)
{
  QTreeWidgetItem* tasks = new QTreeWidgetItem(item);
  populateItem(tasks, QIcon(":/icons/structure.svg"), tr("Sub-tasks"), "", nodeId, Roles::SubTasks);

  QTreeWidgetItem* capabilities = new QTreeWidgetItem(item);
  populateItem(capabilities, QIcon(":/icons/structure.svg"), tr("Capabilities"), "", nodeId, Roles::Capabilities);

  QTreeWidgetItem* flows = new QTreeWidgetItem(item);
  populateItem(flows, QIcon(":/icons/behaviour.svg"), tr("Flows"), "", nodeId, Roles::Flows);

  QTreeWidgetItem* properties = new QTreeWidgetItem(item);
  populateItem(properties, QIcon(":/icons/verification.svg"), tr("Properties"), "", nodeId, Roles::VerificationProperty);
}

VoidResult SystemMenu::addRootNode(PNodeSaveInfo nodeInfo)
{
  auto* item = new QTreeWidgetItem();
  populateItem(item, QIcon(":/icons/task.svg"), nodeInfo->getNodeName(), nodeInfo->getnodeId(), nodeInfo->getid(), Roles::NodeRole);

  // Always insert root nodes before the Pipelines group.
  int index = topLevelItemCount();
  if (auto* pipelineRoot = getItemById(PIPELINE_ROOT))
  {
    const int pipelineIndex = indexOfTopLevelItem(pipelineRoot);
    if (pipelineIndex >= 0)
      index = pipelineIndex;
  }

  insertTopLevelItem(index, item);

  return VoidResult();
}

VoidResult SystemMenu::addLeafNode(PNodeSaveInfo nodeInfo)
{
  const auto parentId = nodeInfo->getparentId();
  if (parentId.isEmpty())
    return VoidResult::Failed("No parent found, this should have been a root");

  auto parentItem = getOrCreateChildGroup(parentId, nodeInfo->getnodeId() == ConfigKeys::TASK_NODE ? Roles::SubTasks : Roles::Capabilities);
  if (!parentItem)
    return VoidResult::Failed("The parent node is not on the tree");

  QTreeWidgetItem* item = new QTreeWidgetItem(parentItem);
  populateItem(item, QIcon(":/icons/capability.svg"), nodeInfo->getNodeName(), nodeInfo->getnodeId(), nodeInfo->getid(), Roles::NodeRole);

  return VoidResult();
}

QTreeWidgetItem* SystemMenu::getOrCreateGroup(const QString& id, Roles role, QTreeWidgetItem* parent)
{
  if (auto* existing = getItemById(id))
    return existing;

  auto* group = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(this);

  switch (role)
  {
    case Roles::SubTasks:
      populateItem(group, QIcon(":/icons/structure.svg"), tr("Sub-tasks"), "", id, Roles::SubTasks);
      break;

    case Roles::Capabilities:
      populateItem(group, QIcon(":/icons/structure.svg"), tr("Capabilities"), "", id, Roles::Capabilities);
      break;

    case Roles::Flows:
      populateItem(group, QIcon(":/icons/behaviour.svg"), tr("Flows"), "", id, Roles::Flows);
      break;

    case Roles::VerificationProperty:
      populateItem(group, QIcon(":/icons/verification.svg"), tr("Properties"), "", id, Roles::VerificationProperty);
      break;

    case Roles::PipelineRoot:
      populateItem(group, QIcon(":/icons/pipeline.svg"), tr("Pipelines"), "", id, Roles::PipelineRoot);
      break;

    default:
      assert(false && "Invalid role for group");
      delete group;
      return nullptr;
  }

  return group;
}

QTreeWidgetItem* SystemMenu::getOrCreateChildGroup(const QString& parentId, Roles role)
{
  auto* parent = findParentItemByRole(parentId, role);
  if (!parent)
    return nullptr;

  if (parent->data(TYPE_DATA, Qt::UserRole) == role)
    return parent;

  QString groupId;

  switch (role)
  {
    case Roles::SubTasks:
      groupId = parentId + "::subtasks";
      break;

    case Roles::Capabilities:
      groupId = parentId + "::capabilities";
      break;

    case Roles::Flows:
      groupId = parentId + "::flows";
      break;

    case Roles::VerificationProperty:
      groupId = parentId + "::properties";
      break;

    default:
      assert(false && "Invalid role for child group");
      return nullptr;
  }

  return getOrCreateGroup(groupId, role, parent);
}

QTreeWidgetItem* SystemMenu::getItemById(const QString& id) const
{
  for (QTreeWidgetItemIterator it(const_cast<SystemMenu*>(this)); *it; ++it)
    if ((*it)->data(ID_DATA, Qt::UserRole).toString() == id)
      return *it;

  return nullptr;
}

QTreeWidgetItem* SystemMenu::findParentItemByRole(const QString& id, Roles role) const
{
  auto parent = getItemById(id);
  if (!parent)
    return nullptr;

  for (int i = 0; i < parent->childCount(); ++i)
  {
    auto* child = parent->child(i);
    if (child->data(TYPE_DATA, Qt::UserRole) == role)
      return child;
  }

  return parent;
}

void SystemMenu::removeGroupIfEmpty(QTreeWidgetItem* group)
{
  if (!group)
    return;

  if (group->childCount() > 0)
    return;

  // Only remove organizational groups, not normal nodes.
  const auto role = static_cast<Roles>(group->data(TYPE_DATA, Qt::UserRole).toInt());
  switch (role)
  {
    case Roles::SubTasks:
    case Roles::Capabilities:
    case Roles::Flows:
    case Roles::PipelineRoot:
    case Roles::VerificationProperty:
      break;

    default:
      return;
  }

  if (auto* parent = group->parent())
  {
    parent->removeChild(group);
    delete group;
    return;
  }

  const int index = indexOfTopLevelItem(group);
  if (index >= 0)
  {
    takeTopLevelItem(index);
    delete group;
  }
}

void SystemMenu::setSubtreeExpanded(QTreeWidgetItem* item, bool expanded)
{
  if (!item)
    return;

  item->setExpanded(expanded);

  for (int i = 0; i < item->childCount(); ++i)
    setSubtreeExpanded(item->child(i), expanded);
}

void SystemMenu::showContextMenu(const QPoint& pos)
{
  QTreeWidgetItem* selectedItem = itemAt(pos);
  if (!selectedItem)
    return;

  QMenu contextMenu(this);
  contextMenu.setFixedWidth(Config::MENU_WIDTH);

  if (selectedItem)
  {
    const auto role = (Roles)selectedItem->data(TYPE_DATA, Qt::UserRole).toInt();
    const auto dataId = selectedItem->data(ID_DATA, Qt::UserRole).toString();
    if (isNodeType(role))
    {
      contextMenu.addAction(iconFromTheme("search"), tr("Focus"), this, [this, selectedItem]() {
        emit nodeFocused(selectedItem->data(CANVAS_DATA, Qt::UserRole).toString(), selectedItem->data(ID_DATA, Qt::UserRole).toString());
      });

      if (role == Roles::SubTasks || role == Roles::Capabilities)
        contextMenu.addAction(iconFromTheme("edit-delete"), tr("Delete"), this, [dataId]() { SaveInfo::instance().removeNode(dataId); });
      else if (role == Roles::NodeRole)
        contextMenu.addAction(iconFromTheme("edit-delete"), tr("Delete"), this, [dataId]() {
          if (auto flow = SaveInfo::instance().getFlowWithNode(dataId); flow)
            flow->removeNode(dataId);
        });
      else if (role == Roles::PipelineRole)
        contextMenu.addAction(iconFromTheme("edit-delete"), tr("Delete"), this, [dataId]() {
          if (auto pipeline = SaveInfo::instance().getPipelineWithNode(dataId); pipeline)
            pipeline->removeNode(dataId);
        });
      else if (role == Roles::VerificationPropertyNode)
        contextMenu.addAction(iconFromTheme("edit-delete"), tr("Delete"), this, [dataId]() {
          if (auto property = SaveInfo::instance().getVerificationPropertyWithNode(dataId); property)
            property->removeNode(dataId);
        });
    }
    else if (isFlowType(role))
    {
      contextMenu.addAction(iconFromTheme("document-edit"), tr("Edit"), this, [this, selectedItem]() { editFlow(selectedItem); });
      contextMenu.addAction(iconFromTheme("edit-delete"), tr("Delete"), this, [this, selectedItem]() { removeFlow(selectedItem); });
    }
    else if (role == Roles::Pipeline)
    {
      contextMenu.addAction(iconFromTheme("document-edit"), tr("Edit"), this, [this, dataId]() { emit editPipeline(dataId); });
      contextMenu.addAction(iconFromTheme("edit-delete"), tr("Delete"), this, [this, dataId]() { emit removePipeline(dataId); });
    }

    // Subtree operations are available on any item with children.
    if (selectedItem->childCount() > 0)
    {
      if (!contextMenu.actions().isEmpty())
        contextMenu.addSeparator();

      contextMenu.addAction(iconFromTheme("arrow-down"), tr("Expand all from here"), this, [this, selectedItem]() { setSubtreeExpanded(selectedItem, true); });
      contextMenu.addAction(iconFromTheme("arrow-up"), tr("Collapse all from here"), this, [this, selectedItem]() { setSubtreeExpanded(selectedItem, false); });
    }
  }

  if (!contextMenu.actions().isEmpty())
    contextMenu.addSeparator();

  contextMenu.addAction(iconFromTheme("expand-all"), tr("Expand all"), this, [this]() { expandAll(); });
  contextMenu.addAction(iconFromTheme("collapse-all"), tr("Collapse all"), this, [this]() { collapseAll(); });

  contextMenu.exec(viewport()->mapToGlobal(pos));
}

void SystemMenu::onItemClicked(QTreeWidgetItem* item, int /* column */)
{
  if (!item)
    return;

  const auto role = (Roles)item->data(TYPE_DATA, Qt::UserRole).toInt();
  if (isFlowType(role))
    editFlow(item);
  else if (isNodeType(role))
    emit nodeFocused(item->data(CANVAS_DATA, Qt::UserRole).toString(), item->data(ID_DATA, Qt::UserRole).toString());
  else if (role == Roles::Pipeline)
    emit editPipeline(cleanId(item, ID_DATA));
}

void SystemMenu::editFlow(QTreeWidgetItem* item)
{
  auto group = item->parent();
  if (group == nullptr)
  {
    LOG_WARNING("Invalid flow, it has no parent group");
    return;
  }

  auto node = group->parent();
  if (node == nullptr)
  {
    LOG_WARNING("Invalid flow, it has no parent node");
    return;
  }

  auto nodeId = cleanId(node, ID_DATA);
  auto flowId = cleanId(item, ID_DATA);
  emit flowSelected(flowId, nodeId);
}

void SystemMenu::removeFlow(QTreeWidgetItem* item)
{
  auto node = item->parent();
  if (node == nullptr)
  {
    LOG_WARNING("Invalid flow, it has no parent");
    return;
  }

  auto nodeId = cleanId(node, ID_DATA);
  auto flowId = cleanId(item, ID_DATA);
  const auto role = item->data(TYPE_DATA, Qt::UserRole);

  // Update the model and let the events handle the rest
  if (role == Roles::FlowRole)
    SaveInfo::instance().removeFlowFromNode(flowId, nodeId);
  else if (role == Roles::VerificationPropertyRole)
    SaveInfo::instance().removeVerificationPropertyFromNode(flowId, nodeId);
  else
    LOG_WARNING("Could not remove item ({}, {}) with role: {}", nodeId, flowId, role.toInt());
}

QString SystemMenu::cleanId(const QTreeWidgetItem* item, const int id, const Qt::ItemDataRole role) const
{
  auto data = item->data(id, role).toString();
  return data.section("::", 0, 0);
}

void SystemMenu::resizeEvent(QResizeEvent* event)
{
  QTreeWidget::resizeEvent(event);
  resizeColumns();
}

void SystemMenu::resizeColumns(int changedColumn, int requestedWidth)
{
  if (mAdjustingColumns.Value())
    return;

  const int totalWidth = viewport()->width();
  if (totalWidth <= 0)
    return;

  mAdjustingColumns.SetUnconditionally(true);

  int nameWidth = 0;
  if (totalWidth <= 2 * MIN_COLUMN_WIDTH)
  {
    // Not enough room to respect the minimum for both columns.
    nameWidth = totalWidth / 2;
  }
  else if (changedColumn == NAME_COLUMN)
  {
    nameWidth = std::clamp(requestedWidth, MIN_COLUMN_WIDTH, totalWidth - MIN_COLUMN_WIDTH);

    mNameColumnRatio = static_cast<qreal>(nameWidth) / totalWidth;
  }
  else if (changedColumn == TYPE_COLUMN)
  {
    const int typeWidth = std::clamp(requestedWidth, MIN_COLUMN_WIDTH, totalWidth - MIN_COLUMN_WIDTH);
    nameWidth = totalWidth - typeWidth;
    mNameColumnRatio = static_cast<qreal>(nameWidth) / totalWidth;
  }
  else
  {
    // Parent widget was resized: preserve the user's chosen ratio.
    nameWidth = static_cast<int>(totalWidth * mNameColumnRatio);
    nameWidth = std::clamp(nameWidth, MIN_COLUMN_WIDTH, totalWidth - MIN_COLUMN_WIDTH);
  }

  header()->resizeSection(NAME_COLUMN, nameWidth);
  header()->resizeSection(TYPE_COLUMN, totalWidth - nameWidth);

  mAdjustingColumns.SetUnconditionally(false);
}

bool SystemMenu::isNodeType(Roles role) const
{
  return role == Roles::NodeRole || role == Roles::PipelineRole || role == Roles::VerificationPropertyNode || role == Roles::SubTasks ||
         role == Roles::Capabilities;
}

bool SystemMenu::isFlowType(Roles role) const
{
  return role == Roles::FlowRole || role == Roles::VerificationPropertyRole;
}
