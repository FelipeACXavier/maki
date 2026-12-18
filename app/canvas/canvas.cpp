#include "canvas.h"

#include <QBuffer>
#include <QClipboard>
#include <QGraphicsSceneDragDropEvent>
#include <QGridLayout>
#include <QIcon>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QUndoStack>
#include <memory>

#include "app_configs.h"
#include "behaviour_canvas.h"
#include "canvas/behaviour/sub_flow.h"
#include "canvas/edge_router.h"
#include "canvas/elements/flow.h"
#include "canvas/elements/node.h"
#include "canvas/elements/transition.h"
#include "canvas/node_factory.h"
#include "canvas/structure/capability_node.h"
#include "canvas/structure/empty_slot.h"
#include "canvas_view.h"
#include "config.h"
#include "config_table.h"
#include "document/document_cloner.h"
#include "document/flow_info.h"
#include "document/node_info.h"
#include "document/save_info.h"
#include "keys.h"
#include "logging.h"
#include "macros.h"
#include "notifications.h"
#include "result.h"
#include "style_helpers.h"
#include "undo_commands/add_node.h"
#include "undo_commands/add_transition.h"
#include "undo_commands/align.h"
#include "undo_commands/batch_remove.h"
#include "undo_commands/distribute.h"
#include "undo_commands/toggle_label.h"
#include "widgets/controls/canvas_control_widget.h"
#include "widgets/controls/capability_call_selector.h"
#include "widgets/controls/capability_selector.h"
#include "widgets/controls/flow_and_cap_call_selector.h"
#include "widgets/controls/suggestion_menu.h"
#include "widgets/controls/task_node_menu.h"
#include "widgets/editor/editor_workspace.h"

static constexpr auto MAKI_CLIPBOARD_MIME = "application/x-maki-copied-nodes";
#define APPLY_ON_ALL(NODE_ITEMS, METHOD, ...)                                            \
  do                                                                                     \
  {                                                                                      \
    for (auto&& makiItem : (NODE_ITEMS))                                                 \
    {                                                                                    \
      LOG_DEBUG("Applying method on node: {} {}", makiItem->id(), makiItem->nodeType()); \
      makiItem->METHOD(__VA_ARGS__);                                                     \
    }                                                                                    \
  } while (false)

Canvas::Canvas(const QString& canvasId, std::shared_ptr<EdgeRouter> router, QObject* parent)
    : QGraphicsScene(parent)
    , mRouter(router)
    , mId(canvasId)
    , mCopiedNodes({})
{
  setBackgroundBrush(Qt::transparent);

  mUndoStack = new QUndoStack(this);
  mUndoStack->setUndoLimit(20);

  connect(this, &QGraphicsScene::selectionChanged, this, &Canvas::onSelectionChanged);
  mDocumentSubscription = SaveInfo::instance().subscribe([this](const DocumentEvent& event) { onDocumentChanged(event); });

  auto canvasInfo = SaveInfo::instance().canvasInfo(canvasId);
  if (canvasInfo.id() == canvasId)
  {
    LOG_TRACE("Canvas info found: {} -> ({}, {}) {}", canvasId, canvasInfo.center().x(), canvasInfo.center().y(), canvasInfo.scale());
    parentView()->zoom(canvasInfo.scale() / parentView()->getScale());
    parentView()->setScale(canvasInfo.scale());
    parentView()->centerOn(canvasInfo.center());
  }
  else
  {
    LOG_TRACE("Canvas info not found, adding it: {} -> ({}, {}) {}", canvasId, canvasInfo.center().x(), canvasInfo.center().y(), canvasInfo.scale());
    // Create this canvas in the document
    canvasInfo.setId(canvasId);
    canvasInfo.setCenter(parentView()->getCenter());
    canvasInfo.setScale(parentView()->getScale());
    SaveInfo::instance().setCanvasInfo(canvasInfo);
  }

  connect(parentView(), &CanvasView::canvasChanged, this, [canvasId](const QPointF& point, const qreal scale) {
    LOG_TRACE("Saving canvas info: {} -> ({}, {}) {}", canvasId, point.x(), point.y(), scale);
    SaveInfo::instance().setCanvasInfo(CanvasSaveInfo(canvasId, point, scale));
  });
}

Canvas::~Canvas()
{
  mDocumentSubscription.reset();
  disconnect(this, &QGraphicsScene::selectionChanged, this, &Canvas::onSelectionChanged);
  if (auto* parent = parentView())
    disconnect(parent, &CanvasView::canvasChanged, this, nullptr);
}

QString Canvas::id() const
{
  return mId;
}

Types::LibraryTypes Canvas::type() const
{
  return Types::LibraryTypes::UNKNOWN;
}

QUndoStack* Canvas::undoStack() const
{
  return mUndoStack;
}

std::shared_ptr<EdgeRouter> Canvas::router() const
{
  return mRouter;
}

QList<NodeItem*> Canvas::availableNodes()
{
  QList<NodeItem*> nodes;
  for (auto& item : items())
    if (item->type() == NodeItem::Type)
      nodes.push_back(static_cast<NodeItem*>(item));

  return nodes;
}

void Canvas::onDocumentChanged(const DocumentEvent& event)
{
  LOG_TRACE("Event received: {}", maki::toString(event.type));
  switch (event.type)
  {
    case DocumentEvent::Type::NodeAdded:
    {
      const auto* data = std::get_if<NodeEvent>(&event.data);
      if (!data)
        return;

      if (type() != Types::LibraryTypes::STRUCTURAL && data->ownerFlowId != id())
        return;

      auto info = SaveInfo::instance().getNodeWithId(data->id);
      if (!info)
        return;

      // The model contains the node, but this canvas might already have materialized it.
      if (findNodeWithId(data->id))
        return;

      NodeItem* node = materializeNode(info, findNodeWithId(info->getparentId()), data->creation);
      if (!node)
        return;

      // Only the canvas that requested the creation should
      // apply creation-specific UI behavior.
      auto it = mPendingCreations.find(data->id);
      if (it != mPendingCreations.end())
      {
        const Config::NodeCreation creation = it.value();
        mPendingCreations.erase(it);

        clearSelectedNodes();
        selectNode(node, true);

        if (creation == Config::NodeCreation::Dropping)
          suggestCapability(node);
      }

      break;
    }
    case DocumentEvent::Type::NodeRemoved:
    {
      const auto* data = std::get_if<NodeEvent>(&event.data);
      if (!data)
        return;

      auto node = findNodeWithId(data->id);
      if (!node)
      {
        LOG_DEBUG("Could not find node with id: {}", data->id);
        return;
      }

      auto toRemove = removeNode(node);
      // Delete children before parents (important if parent owns child QGraphicsItems)
      for (int i = toRemove.size() - 1; i >= 0; --i)
      {
        if (const auto* removedNode = qgraphicsitem_cast<NodeItem*>(toRemove[i]))
          LOG_DEBUG("Deleting: {}, has parent: {}", removedNode->id(), removedNode->parentNode() != nullptr);

        delete toRemove[i];
      }
      break;
    }
    case DocumentEvent::Type::NodeModified:
    {
      const auto* data = std::get_if<NodeEvent>(&event.data);
      if (!data)
        return;

      if (auto* node = findNodeWithId(data->id))
        node->setProperty(data->propertyId, data->propertyValue);

      break;
    }
    case DocumentEvent::Type::FlowAdded:
    {
      const auto* data = std::get_if<FlowEvent>(&event.data);
      if (!data)
        return;

      auto* node = findNodeWithId(data->ownerNodeId);
      if (!node)
        return;

      if (auto flow = SaveInfo::instance().getFlowWithId(data->id))
      {
        node->createFlow(flow);
        if (data->openAssociatedCanvas)
          emit openFlow(flow, node->id(), maki::FocusProperties::internal());
      }
      break;
    }
    case DocumentEvent::Type::FlowRemoved:
    {
      const auto* data = std::get_if<FlowEvent>(&event.data);
      if (!data)
        return;

      auto* node = findNodeWithId(data->ownerNodeId);
      if (!node)
        return;

      onFlowRemoved(data->id, data->ownerNodeId);

      break;
    }
    case DocumentEvent::Type::FlowModified:
    {
    }
    case DocumentEvent::Type::TransitionAdded:
    {
      const auto* data = std::get_if<TransitionEvent>(&event.data);
      if (!data)
        return;

      if (data->ownerFlowId != id())
        return;

      auto info = SaveInfo::instance().getTransitionWithId(data->id);
      if (!info)
        return;

      materializeTransition(info);
      break;
    }
    case DocumentEvent::Type::TransitionRemoved:
    {
      const auto* data = std::get_if<TransitionEvent>(&event.data);
      if (!data)
        return;

      if (data->ownerFlowId != id())
        return;

      auto transition = findTransitionWithId(data->id);
      if (!transition)
      {
        LOG_DEBUG("Could not find transition with id: {}", data->id);
        return;
      }

      removeTransition(transition);
      delete transition;
      break;
    }
    case DocumentEvent::Type::TransitionModified:
    {
    }
    case DocumentEvent::Type::BatchCreationDone:
    {
      const auto* data = std::get_if<BatchEvent>(&event.data);
      if (!data)
        return;

      if (data->canvasId != id())
        return;

      for (const auto& nodeId : data->createdNodes)
        ensureMinimumSpacing(nodeId, false);

      autoRoute();
    }
    default:
      break;
  }
}

void Canvas::onSelectionChanged()
{
  const auto selected = selectedItems();
  mSelectedNodes.erase(std::remove_if(mSelectedNodes.begin(), mSelectedNodes.end(), [&selected](NodeItem* node) { return !selected.contains(node); }),
                       mSelectedNodes.end());

  for (auto* item : selected)
    if (auto* node = qgraphicsitem_cast<NodeItem*>(item))
      if (!mSelectedNodes.contains(node))
        mSelectedNodes.append(node);
}

void Canvas::dragEnterEvent(QGraphicsSceneDragDropEvent* event)
{
  if (event->mimeData()->hasFormat(Constants::TYPE_NODE))
  {
    QByteArray data = event->mimeData()->data(Constants::TYPE_NODE);
    QDataStream stream(&data, QIODevice::ReadOnly);
    NodeSaveInfo info;
    stream >> info;
    mDraggedNodeType = info.getnodeId();

    event->acceptProposedAction();
    return;
  }

  QGraphicsScene::dragEnterEvent(event);
}

void Canvas::dragMoveEvent(QGraphicsSceneDragDropEvent* event)
{
  if (!event->mimeData()->hasFormat(Constants::TYPE_NODE))
  {
    QGraphicsScene::dragMoveEvent(event);
    return;
  }

  if (!mDraggedNodeType)
  {
    event->ignore();
    return;
  }

  const auto config = getNodeConfig(mDraggedNodeType.value());
  if (!config || config->libraryType != type() || !event->possibleActions().testFlag(Qt::MoveAction))
  {
    event->setDropAction(Qt::IgnoreAction);
    event->ignore();
    return;
  }

  const QSize size = {50, 50};
  const QPointF center = event->scenePos();
  const QRectF dragRect(center.x() - size.width() / 2.0, center.y() - size.height() / 2.0, size.width(), size.height());

  updateCapabilityDropPreview(dragRect);
  if (config->libraryType == Types::LibraryTypes::STRUCTURAL && config->type != ConfigKeys::TASK_NODE)
  {
    auto* parent = nodeAt(dragRect);
    if (!parent || parent->nodeType() != ConfigKeys::TASK_NODE)
    {
      event->setDropAction(Qt::IgnoreAction);
      event->ignore();
      return;
    }
    else
    {
      parent->setSelected(true);
    }
  }

  event->setDropAction(Qt::MoveAction);
  event->accept();
}

void Canvas::dropEvent(QGraphicsSceneDragDropEvent* event)
{
  if (!event->mimeData()->hasFormat(Constants::TYPE_NODE))
  {
    event->ignore();
    return;
  }

  // Make sure that no other nodes are selected before dropping
  clearSelectedNodes();

  if (auto* view = parentView())
  {
    view->activateWindow();
    view->setFocus(Qt::MouseFocusReason);
  }

  mDraggedNodeType.reset();
  QByteArray data = event->mimeData()->data(Constants::TYPE_NODE);
  QDataStream stream(&data, QIODevice::ReadOnly);

  auto info = std::make_shared<NodeSaveInfo>();
  stream >> *info;

  info->setId(QUuid::createUuid().toString());
  info->setPosition(event->scenePos());
  info->setScale(parentView()->getScale());

  const auto config = getNodeConfig(info->getnodeId());
  const QSize size = config ? QSize{config->body.width, config->body.height} : QSize{100, 100};
  const QPointF center = event->scenePos();
  const QRectF dragRect(center.x() - size.width() / 2.0, center.y() - size.height() / 2.0, size.width(), size.height());
  if (config->libraryType != type())
  {
    NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "Tried to drop a '{}' node on a '{}' canvas", Types::LibraryTypeToString(config->libraryType),
                   Types::LibraryTypeToString(type()));
    event->ignore();
    return;
  }

  NodeItem* parentNode = nullptr;
  QString subFlowId = Constants::MAIN_SUB_FLOW;
  if (TransitionItem* transition = transitionAt(dragRect))
  {
    if (config && config->libraryType == type())
    {
      if (insertDroppedNodeOnTransition(transition, *info))
      {
        event->acceptProposedAction();
        dynamic_cast<QGraphicsView*>(parent())->setCursor(Qt::ArrowCursor);
        return;
      }
    }
  }

  QGraphicsItem* item = itemAt(event->scenePos(), QTransform());
  if (item)
  {
    if (const auto* capNode = dynamic_cast<CapabilityNode*>(item); capNode && capNode->parentNode())
      parentNode = capNode->parentNode();
    else if (const auto* emptySlot = qgraphicsitem_cast<EmptySlot*>(item); emptySlot && emptySlot->parentItem())
      parentNode = qgraphicsitem_cast<NodeItem*>(emptySlot->parentItem());
    else if (const auto* subFlow = qgraphicsitem_cast<SubFlow*>(item); subFlow)
    {
      parentNode = qgraphicsitem_cast<NodeItem*>(subFlow->parentItem());
      subFlowId = subFlow->id();
    }
    else if (auto* nodeItem = qgraphicsitem_cast<NodeItem*>(item); nodeItem)
      parentNode = nodeItem;
  }

  if (parentNode)
  {
    if (!parentNode->acceptDrops())
    {
      NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "Tried to drop node on parent that does not accept drops");
      event->ignore();
      return;
    }
    else if (config->type == ConfigKeys::TASK_NODE)
    {
      NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "Task node cannot be dropped on another task");
      event->ignore();
      return;
    }
  }

  if (parentNode)
  {
    info->setParentId(parentNode->id());
    info->setParentSubFlow(subFlowId);
  }

  undoStack()->push(new AddNodeCommand(this, *info, Config::NodeCreation::Dropping));
  event->acceptProposedAction();

  // Make sure we show that we are no longer dragging
  dynamic_cast<QGraphicsView*>(parent())->setCursor(Qt::ArrowCursor);
}

bool Canvas::insertDroppedNodeOnTransition(TransitionItem* /* transition */, NodeSaveInfo /* info */)
{
  return false;
}

bool Canvas::insertNodeOnTransition(TransitionItem* transition, NodeItem* node)
{
  return false;
}

void Canvas::updateCapabilityDropPreview(const QPointF& scenePos, const QGraphicsItem* toIgnore)
{
  if (TransitionItem* transition = transitionAt(scenePos, toIgnore))
  {
    transition->setSelected(true);
    return;
  }

  clearSelection();
}

void Canvas::updateCapabilityDropPreview(const QRectF& sceneRect, const QGraphicsItem* toIgnore)
{
  if (TransitionItem* transition = transitionAt(sceneRect, toIgnore); transition)
  {
    transition->setSelected(true);
    return;
  }

  clearSelection();
}

bool belongsTo(const QGraphicsItem* item, const QGraphicsItem* child)
{
  for (QGraphicsItem* parent = item->parentItem(); parent; parent = parent->parentItem())
    if (parent == child)
      return true;

  return false;
}

TransitionItem* Canvas::transitionAt(const QPointF& scenePos, const QGraphicsItem* toIgnore) const
{
  for (QGraphicsItem* item : items(scenePos, Qt::IntersectsItemShape, Qt::DescendingOrder))
  {
    if (!item)
      continue;

    if (item == toIgnore || belongsTo(item, toIgnore))
      continue;

    if (item->type() == TransitionItem::Type)
    {
      auto t = qgraphicsitem_cast<TransitionItem*>(item);
      if (belongsTo(t->source(), toIgnore) || belongsTo(t->destination(), toIgnore))
        continue;

      return t;
    }

    for (auto* parent = item->parentItem(); parent; parent = parent->parentItem())
    {
      if (parent == toIgnore || belongsTo(parent, toIgnore))
        break;

      if (parent->type() == TransitionItem::Type)
        return qgraphicsitem_cast<TransitionItem*>(parent);
    }
  }

  return nullptr;
}

TransitionItem* Canvas::transitionAt(const QRectF& sceneRect, const QGraphicsItem* toIgnore) const
{
  const auto hitItems = items(sceneRect, Qt::IntersectsItemShape, Qt::DescendingOrder);

  const auto isInvalidTransition = [this, toIgnore](const TransitionItem* transition) {
    if (!transition)
      return true;

    const auto* ignoredNode = qgraphicsitem_cast<const NodeItem*>(toIgnore);
    if (!ignoredNode)
      return false;

    const auto* source = transition->source();
    const auto* destination = transition->destination();

    if (!source || !destination)
      return true;

    // Transition directly connected to the moving node.
    if (source == ignoredNode || destination == ignoredNode)
      return true;

    // Transition belongs to the moving node's semantic subtree.
    if (isDescendantOf(source, ignoredNode) || isDescendantOf(destination, ignoredNode))
      return true;

    return false;
  };

  for (auto* item : hitItems)
  {
    if (!item)
      continue;

    // Ignore graphics belonging directly to the moving item.
    if (item == toIgnore || belongsTo(item, toIgnore))
      continue;

    TransitionItem* transition = nullptr;
    if (item->type() == TransitionItem::Type)
    {
      transition = qgraphicsitem_cast<TransitionItem*>(item);
    }
    else
    {
      for (auto* parent = item->parentItem(); parent; parent = parent->parentItem())
      {
        if (parent == toIgnore || belongsTo(parent, toIgnore))
          break;

        if (parent->type() == TransitionItem::Type)
        {
          transition = qgraphicsitem_cast<TransitionItem*>(parent);
          break;
        }
      }
    }

    if (isInvalidTransition(transition))
      continue;

    return transition;
  }

  return nullptr;
}

NodeItem* Canvas::nodeAt(const QPointF& scenePos, const QGraphicsItem* toIgnore) const
{
  QGraphicsItem* item = firstValidItemAt(scenePos, [](QGraphicsItem* candidate) { return candidate->type() == NodeItem::Type; });
  if (item)
    return qgraphicsitem_cast<NodeItem*>(item);

  return nullptr;
}

NodeItem* Canvas::nodeAt(const QRectF& sceneRect, const QGraphicsItem* toIgnore) const
{
  QGraphicsItem* item = firstValidItemAt(sceneRect, [](QGraphicsItem* candidate) { return candidate->type() == NodeItem::Type; });
  if (item)
    return qgraphicsitem_cast<NodeItem*>(item);

  return nullptr;
}

bool Canvas::isModifierSet(QGraphicsSceneMouseEvent* event, Qt::KeyboardModifier modifier)
{
  return (event->modifiers() & modifier) > 0;
}

bool Canvas::canAddTransition(NodeItem* /* node */, PortItem* /* port */) const
{
  return false;
}

TransitionConfig Canvas::nextTransition(NodeItem* /* node */) const
{
  return TransitionConfig{};
}

void Canvas::ensureMinimumSpacing(const QString& /* nodeId */, bool /* reroute */)
{
}

void Canvas::addTransition(TransitionItem* /* transition */)
{
}

void Canvas::removeTransition(TransitionItem* /* transition */)
{
}

bool Canvas::beginTransitionFromOutPort(PortItem* port, const QPointF& cursorScenePos)
{
  if (!port || !port->canStartTransition())
    return false;

  NodeItem* node = port->nodeItem();
  if (!node || !canAddTransition(node, port))
    return false;

  mNode = node;
  mTransition = new TransitionItem(std::make_shared<TransitionSaveInfo>());
  mTransition->setZValue(node->zValue() - 1);
  LOG_TRACE("Node: {} ZValue: {} {}", qPrintable(node->nodeId()), node->zValue(), mTransition->zValue());
  TransitionConfig config;
  if (port->isOut())
  {
    config = nextTransition(node);
  }
  else
  {
    config.event = port->defaultTransitionEvent();
    config.label = port->defaultTransitionLabel();
  }

  mTransition->setEvent(config.event);
  mTransition->setName(config.label);
  mTransition->setStart(node->id(), port->anchorScenePos(), {0, 0}, port->kind(), port->subFlow());
  mTransition->setEnd(Constants::TMP_CONNECTION_ID, cursorScenePos, {0, 0}, Types::Port::IN, Constants::MAIN_SUB_FLOW);

  addItem(mTransition);
  parentView()->setDragMode(QGraphicsView::NoDrag);
  return true;
}

bool Canvas::nodeClickHandler(QGraphicsSceneMouseEvent* event, QGraphicsItem* item)
{
  NodeItem* node = qgraphicsitem_cast<NodeItem*>(item);
  if (isModifierSet(event, Qt::ControlModifier))
  {
    nodeClicked(node);
    selectNode(node, !node->isSelected());
    event->accept();
    return false;
  }
  // else
  // {
  //   selectNode(node, true);
  // }

  return true;
}

bool Canvas::transitionClickHandler(QGraphicsSceneMouseEvent* event, QGraphicsItem* item)
{
  if (TransitionItem* transition = qgraphicsitem_cast<TransitionItem*>(item))
  {
    transition->setSelected(true);
    emit transitionSelected(transition->id());
    return true;
  }

  return false;
}

QGraphicsItem* Canvas::firstValidItemAt(const QPointF& scenePos, const std::function<bool(QGraphicsItem*)>& predicate) const
{
  const auto hitItems = items(scenePos, Qt::IntersectsItemShape, Qt::DescendingOrder);
  for (auto* item : hitItems)
  {
    if (!item)
      continue;

    if (!predicate || predicate(item))
      return item;
  }

  return nullptr;
}

QGraphicsItem* Canvas::firstValidItemAt(const QRectF& sceneRect, const std::function<bool(QGraphicsItem*)>& predicate) const
{
  const auto hitItems = items(sceneRect, Qt::IntersectsItemShape, Qt::DescendingOrder);
  for (auto* item : hitItems)
  {
    if (!item)
      continue;

    if (!predicate || predicate(item))
      return item;
  }

  return nullptr;
}

void Canvas::mousePressEvent(QGraphicsSceneMouseEvent* event)
{
  if (event->button() == Qt::LeftButton)
  {
    mStartDragPosition = event->scenePos();
    mMouseDown = true;

    // Ports that may initiate a transition get priority over overlapping
    // subflow/frame/path graphics.
    QGraphicsItem* item = firstValidItemAt(event->scenePos(), [](QGraphicsItem* candidate) {
      if (auto* port = qgraphicsitem_cast<PortItem*>(candidate))
        return port->canStartTransition();

      return false;
    });

    // If no valid start port was hit, fall back to the topmost item.
    if (!item)
      item = firstValidItemAt(event->scenePos(), nullptr);

    if (!item || item->type() == SubFlow::Type)
    {
      LOG_TRACE("Clearing selected nodes");

      mSelectionStart = event->scenePos();

      auto color = Config::HIGHLIGHT;
      color.setAlpha(15);

      mSelectionRect = addRect(QRectF(mSelectionStart, mSelectionStart), QPen(color, 1, Qt::DashLine), QColor(color));

      mSelectionRect->setZValue(1'000'000);

      mSelectedNodes.clear();
      clearSelectedNodes();
      clearNodeControls();

      QGraphicsScene::mousePressEvent(event);
      return;
    }

    if (item->type() == PortItem::Type)
    {
      auto* port = qgraphicsitem_cast<PortItem*>(item);
      if (!beginTransitionFromOutPort(port, event->scenePos()))
        return;

      event->accept();
      return;
    }

    if (item->type() == NodeItem::Type)
    {
      if (!nodeClickHandler(event, item))
        return;
    }
    else if (item->type() == TransitionItem::Type)
    {
      if (!transitionClickHandler(event, item))
        return;
    }
    else if (item->type() == QGraphicsTextItem::Type || item->type() == QGraphicsSvgItem::Type)
    {
      auto* parent = item->parentItem();

      if (parent && parent->type() == NodeItem::Type)
      {
        if (!nodeClickHandler(event, parent))
          return;
      }
      else if (parent && parent->type() == TransitionItem::Type)
      {
        if (!transitionClickHandler(event, parent))
          return;
      }
    }
  }
  else if (event->button() == Qt::MiddleButton)
  {
    parentView()->setDragMode(QGraphicsView::NoDrag);
  }

  QGraphicsScene::mousePressEvent(event);
}

void Canvas::mouseMoveEvent(QGraphicsSceneMouseEvent* event)
{
  if (mTransition)
  {
    mTransition->move(Constants::TMP_CONNECTION_ID, event->scenePos());
    clearSelection();
    if (QGraphicsItem* item = itemAt(event->scenePos(), QTransform()))
    {
      NodeItem* node = nullptr;
      if (item->type() == NodeItem::Type)
        node = qgraphicsitem_cast<NodeItem*>(item);
      else if (item->type() == QGraphicsTextItem::Type || item->type() == QGraphicsSvgItem::Type)
        node = qgraphicsitem_cast<NodeItem*>(item->parentItem());
      else if (item->type() == PortItem::Type)
        node = qgraphicsitem_cast<PortItem*>(item)->nodeItem();

      if (node)
        node->setSelected(true);
    }
  }
  else if (mMouseDown)
  {
    const int dist = (event->scenePos() - event->buttonDownScreenPos(Qt::LeftButton)).manhattanLength();
    if (!mDragging && dist >= 400)
      mDragging = true;

    if (mSelectionRect)
    {
      mSelectionRect->setRect(QRectF(mSelectionStart, event->scenePos()).normalized());
      event->accept();
      return;
    }
  }

  QGraphicsScene::mouseMoveEvent(event);
}

void Canvas::mouseReleaseEvent(QGraphicsSceneMouseEvent* event)
{
  parentView()->setDragMode(QGraphicsView::RubberBandDrag);
  QGraphicsItem* item = itemAt(event->scenePos(), QTransform());
  if (mTransition)
  {
    if (event->button() == Qt::LeftButton)
    {
      const NodeItem* node = nullptr;
      const PortItem* targetPort = nullptr;
      const auto hitItems = items(event->scenePos(), Qt::IntersectsItemShape, Qt::DescendingOrder);

      // First, prefer an explicit valid destination port.
      for (auto* candidate : hitItems)
      {
        if (!candidate)
          continue;

        if (auto* port = qgraphicsitem_cast<PortItem*>(candidate))
        {
          if (!port->canEndTransition())
            continue;

          targetPort = port;
          node = port->nodeItem();

          LOG_DEBUG("Dropped on destination port: {}", static_cast<int>(port->kind()));
          break;
        }
      }

      // If no port was hit, fall back to a node.
      if (!node)
      {
        for (auto* candidate : hitItems)
        {
          if (!candidate)
            continue;

          if (auto* hitNode = qgraphicsitem_cast<NodeItem*>(candidate))
          {
            node = hitNode;
            targetPort = hitNode->getPort(Types::Port::IN);
            LOG_DEBUG("Dropped on node");
            break;
          }

          if (candidate->type() == QGraphicsTextItem::Type || candidate->type() == QGraphicsSvgItem::Type)
          {
            auto* parent = candidate->parentItem();

            if (parent && parent->type() == NodeItem::Type)
            {
              node = qgraphicsitem_cast<NodeItem*>(parent);
              targetPort = node->getPort(Types::Port::IN);
              LOG_DEBUG("Dropped on node graphics child");
              break;
            }
          }
        }
      }

      if (node && targetPort)
      {
        mTransition->setEnd(node->id(), targetPort->anchorScenePos(), {0, 0}, targetPort->kind(), targetPort->subFlow());

        const auto info = mTransition->saveInfo();

        // Remove temporary transition before AddTransitionCommand recreates it.
        removeItem(mTransition);
        undoStack()->push(new AddTransitionCommand(this, info));
      }
      else
      {
        removeItem(mTransition);
      }

      mTransition = nullptr;
      mNode = nullptr;
    }
  }
  else if (item && (!mSelectionRect || item != mSelectionRect))
  {
    if (!mDragging)
    {
      NodeItem* node = nullptr;

      if (item->type() == NodeItem::Type)
      {
        node = static_cast<NodeItem*>(item);
      }
      else if ((item->type() == QGraphicsTextItem::Type || item->type() == QGraphicsSvgItem::Type) && item->parentItem() &&
               item->parentItem()->type() == NodeItem::Type)
      {
        node = static_cast<NodeItem*>(item->parentItem());
      }

      if (node)
      {
        // We cannot clear if there are multiple nodes selected.
        if (selectedItems().size() < 2)
          clearSelectedNodes();

        nodeClicked(node);
        selectNode(node, true);
      }
    }
    else
    {
      clearSelection();
    }
  }
  else
  {
    if (parentView()->dragMode() == QGraphicsView::RubberBandDrag && !isModifierSet(event, Qt::ControlModifier))
    {
      const bool draggingFromRight = mStartDragPosition.x() > event->scenePos().x();
      const QPainterPath selectionPath = selectionArea();
      for (QGraphicsItem* selectedItem : selectedItems())
      {
        const QRectF itemBounds = selectedItem->sceneBoundingRect();

        if ((draggingFromRight && !selectionPath.intersects(itemBounds)) || (!draggingFromRight && !selectionPath.contains(itemBounds)))
          selectedItem->setSelected(false);
      }
    }

    if (mSelectionRect)
    {
      removeItem(mSelectionRect);
      delete mSelectionRect;
      mSelectionRect = nullptr;
    }
  }

  mMouseDown = false;
  mDragging = false;

  QGraphicsScene::mouseReleaseEvent(event);
}

void Canvas::nodeClicked(NodeItem* node)
{
  if (!node)
    return;

  LOG_DEBUG("Selecting node: {}", node->nodeId());

  // Remove if it was already in the list
  mSelectedNodes.removeAll(node);

  // Append as "last clicked"
  mSelectedNodes.append(node);
}

QList<NodeItem*> Canvas::selectedNodes() const
{
  return mSelectedNodes;
}

// ==========================================================================================================
// Alignment and distribution
QList<NodeItem*> Canvas::topLevelSelectedNodes() const
{
  QList<NodeItem*> result;

  const auto selected = selectedNodes();
  // Sometimes cppcheck is very stupid... why would node be a const when we need to append it to result?
  // cppcheck-suppress constVariablePointer
  for (auto* node : selected)
  {
    if (!node)
      continue;

    bool ancestorSelected = false;

    for (auto* parent = node->parentNode(); parent; parent = parent->parentNode())
    {
      if (selected.contains(parent))
      {
        ancestorSelected = true;
        break;
      }
    }

    if (!ancestorSelected)
      result.append(node);
  }

  return result;
}

QHash<Canvas::LayoutScope, QList<NodeItem*>> Canvas::groupNodesByParent(const QList<NodeItem*>& nodes) const
{
  auto scopeOf = [](const NodeItem* node) { return LayoutScope{.parent = node->parentNode(), .subFlowId = node->parentSubFlow()}; };

  QHash<LayoutScope, QList<NodeItem*>> groups;
  for (auto* node : nodes)
  {
    if (!node)
      continue;

    groups[scopeOf(node)].append(node);
  }

  return groups;
}

void Canvas::alignNodeGroup(const QList<NodeItem*>& nodes, Types::AlignmentMode mode, Types::AlignmentDirection direction)
{
  if (nodes.size() < 2)
    return;

  const NodeItem* reference = nodes.first();
  if (!reference)
    return;

  const QRectF referenceRect = reference->sceneAlignRect();
  if (mode == Types::AlignmentMode::HORIZONTAL)
  {
    qreal targetX = 0.0;
    switch (direction)
    {
      case Types::AlignmentDirection::START:
        targetX = referenceRect.left();
        break;

      case Types::AlignmentDirection::END:
        targetX = referenceRect.right();
        break;

      case Types::AlignmentDirection::CENTER:
      default:
        targetX = referenceRect.center().x();
        break;
    }

    for (auto* node : nodes)
    {
      if (!node || node == reference)
        continue;

      const QRectF rect = node->sceneAlignRect();

      qreal deltaX = 0.0;
      switch (direction)
      {
        case Types::AlignmentDirection::START:
          deltaX = targetX - rect.left();
          break;

        case Types::AlignmentDirection::END:
          deltaX = targetX - rect.right();
          break;

        case Types::AlignmentDirection::CENTER:
        default:
          deltaX = targetX - rect.center().x();
          break;
      }

      node->updatePosition(node->pos() + QPointF(deltaX, 0.0), Config::NodeMove::Relayout);
    }
  }
  else
  {
    qreal targetY = 0.0;

    switch (direction)
    {
      case Types::AlignmentDirection::START:
        targetY = referenceRect.top();
        break;

      case Types::AlignmentDirection::END:
        targetY = referenceRect.bottom();
        break;

      case Types::AlignmentDirection::CENTER:
      default:
        targetY = referenceRect.center().y();
        break;
    }

    for (auto* node : nodes)
    {
      if (!node || node == reference)
        continue;

      const QRectF rect = node->sceneAlignRect();

      qreal deltaY = 0.0;

      switch (direction)
      {
        case Types::AlignmentDirection::START:
          deltaY = targetY - rect.top();
          break;

        case Types::AlignmentDirection::END:
          deltaY = targetY - rect.bottom();
          break;

        case Types::AlignmentDirection::CENTER:
        default:
          deltaY = targetY - rect.center().y();
          break;
      }

      node->updatePosition(node->pos() + QPointF(0.0, deltaY), Config::NodeMove::Relayout);
    }
  }
}

void Canvas::createAlignMenu(QMenu* alignMenu, const QList<Types::AlignmentNode>& items)
{
  // QAction* distribute = alignMenu->addAction("Distribute");
  const QAction* alignVCenter = alignMenu->addAction(iconFromTheme("align-vertical-center"), tr("Align V center"));
  connect(alignVCenter, &QAction::triggered, this,
          [this, items]() { requestAlignNodes(items, Types::AlignmentMode::VERTICAL, Types::AlignmentDirection::CENTER); });

  const QAction* alignTop = alignMenu->addAction(iconFromTheme("align-vertical-top"), tr("Align top"));
  connect(alignTop, &QAction::triggered, this, [this, items]() { requestAlignNodes(items, Types::AlignmentMode::VERTICAL, Types::AlignmentDirection::START); });

  const QAction* alignBottom = alignMenu->addAction(iconFromTheme("align-vertical-bottom"), tr("Align bottom"));
  connect(alignBottom, &QAction::triggered, this,
          [this, items]() { requestAlignNodes(items, Types::AlignmentMode::VERTICAL, Types::AlignmentDirection::END); });

  const QAction* alignHCenter = alignMenu->addAction(iconFromTheme("align-horizontal-center"), tr("Align H center"));
  connect(alignHCenter, &QAction::triggered, this,
          [this, items]() { requestAlignNodes(items, Types::AlignmentMode::HORIZONTAL, Types::AlignmentDirection::CENTER); });

  const QAction* alignLeft = alignMenu->addAction(iconFromTheme("align-horizontal-left"), tr("Align left"));
  connect(alignLeft, &QAction::triggered, this,
          [this, items]() { requestAlignNodes(items, Types::AlignmentMode::HORIZONTAL, Types::AlignmentDirection::START); });

  const QAction* alignRight = alignMenu->addAction(iconFromTheme("align-horizontal-right"), tr("Align right"));
  connect(alignRight, &QAction::triggered, this,
          [this, items]() { requestAlignNodes(items, Types::AlignmentMode::HORIZONTAL, Types::AlignmentDirection::END); });

  alignMenu->setIcon(iconFromTheme("align-none"));
  alignMenu->setEnabled(items.size() > 1);

  const auto width = qobject_cast<QGraphicsView*>(parent())->viewport()->width();
  alignMenu->setMinimumWidth(width / 6);
}

void Canvas::requestAlignNodes(const QList<Types::AlignmentNode>& items, Types::AlignmentMode mode, Types::AlignmentDirection direction)
{
  undoStack()->push(new AlignCommand(this, items, mode, direction));
}

void Canvas::alignNodes(const QList<Types::AlignmentNode>& nodes, Types::AlignmentMode mode, Types::AlignmentDirection direction, bool useGiven)
{
  if (nodes.size() < 2)
    return;

  if (useGiven)
  {
    for (const auto& item : nodes)
    {
      auto* node = findNodeWithId(item.id);
      if (!node)
        continue;

      if (!item.pos.isNull())
        node->updatePosition(item.pos, Config::NodeMove::Relayout);
    }

    autoRoute();
    return;
  }

  QList<NodeItem*> resolved;
  for (const auto& item : nodes)
    // cppcheck-suppress constVariablePointer
    if (auto* node = findNodeWithId(item.id); node)
      resolved.append(node);

  const auto groups = groupNodesByParent(resolved);

  for (const auto& group : groups)
    alignNodeGroup(group, mode, direction);

  autoRoute();
}

void Canvas::alignSelectedNodes(Types::AlignmentMode mode)
{
  QList<NodeItem*> items = topLevelSelectedNodes();
  if (items.isEmpty())
    return;

  QList<Types::AlignmentNode> itemIds = {};
  for (const auto node : items)
    if (node != nullptr)
      itemIds.append(Types::AlignmentNode{node->id(), node->pos()});

  requestAlignNodes(itemIds, mode, Types::AlignmentDirection::CENTER);
}

void Canvas::requestDistributeNodes()
{
  QList<NodeItem*> items = topLevelSelectedNodes();
  if (items.isEmpty())
    return;

  QList<Types::AlignmentNode> itemIds = {};
  for (const auto node : items)
    if (node != nullptr)
      itemIds.append(Types::AlignmentNode{node->id(), node->pos()});

  if (!itemIds.isEmpty())
    undoStack()->push(new DistributeCommand(this, itemIds));
}

void Canvas::distributeNodes(const QList<Types::AlignmentNode>& items)
{
  QList<NodeItem*> resolved;
  for (const auto& item : items)
    // cppcheck-suppress constVariablePointer
    if (auto* node = findNodeWithId(item.id))
      resolved.append(node);

  const auto groups = groupNodesByParent(resolved);
  for (auto group : groups)
    distributeNodeGroupHorizontally(group);

  autoRoute();
}

void Canvas::distributeNodeGroupHorizontally(QList<NodeItem*> nodes)
{
  if (nodes.size() < 2)
    return;

  std::sort(nodes.begin(), nodes.end(),
            [](const NodeItem* a, const NodeItem* b) { return a->sceneAlignRect().center().x() < b->sceneAlignRect().center().x(); });

  const NodeItem* parent = nodes.first()->parentNode();
  const auto parentSubFlow = nodes.first()->parentSubFlow();
  QRectF available;
  if (parent)
  {
    // Children inside a container/subflow should use the full available area.
    available = parent->childAreaSceneRect(parentSubFlow);

    constexpr qreal padding = 60.0;
    available.adjust(padding, padding, -padding, -padding);
  }
  else
  {
    // Root-level nodes preserve their current outer span.
    available = nodes.first()->sceneAlignRect();

    for (const auto* node : nodes)
      available = available.united(node->sceneAlignRect());
  }

  if (nodes.size() == 1)
    return;

  qreal totalWidth = std::accumulate(nodes.cbegin(), nodes.cend(), 0, [](qreal total, const auto& node) { return total + node->sceneAlignRect().width(); });
  const qreal spacing = (available.width() - totalWidth) / (nodes.size() - 1);
  qreal x = available.left();
  for (auto* node : nodes)
  {
    const QRectF rect = node->sceneAlignRect();
    const qreal deltaX = x - rect.left();
    node->updatePosition(node->pos() + QPointF(deltaX, 0.0), Config::NodeMove::Relayout);
    x += rect.width() + spacing;
  }
}

void Canvas::distributeNodeGroupVertically(QList<NodeItem*> nodes)
{
  if (nodes.size() < 2)
    return;

  std::sort(nodes.begin(), nodes.end(),
            [](const NodeItem* a, const NodeItem* b) { return a->sceneAlignRect().center().y() < b->sceneAlignRect().center().y(); });

  const NodeItem* parent = nodes.first()->parentNode();
  const auto parentSubFlow = nodes.first()->parentSubFlow();
  QRectF available;
  if (parent)
  {
    available = parent->childAreaSceneRect(parentSubFlow);

    // Let's add some considerable padding...
    constexpr qreal padding = 60.0;
    available.adjust(padding, padding, -padding, -padding);
  }
  else
  {
    available = nodes.first()->sceneAlignRect();
    for (const auto* node : nodes)
      available = available.united(node->sceneAlignRect());
  }

  qreal totalHeight = std::accumulate(nodes.cbegin(), nodes.cend(), 0, [](qreal total, const auto& node) { return total + node->sceneAlignRect().height(); });
  const qreal spacing = (available.height() - totalHeight) / (nodes.size() - 1);
  qreal y = available.top();
  for (auto* node : nodes)
  {
    const QRectF rect = node->sceneAlignRect();
    const qreal deltaY = y - rect.top();
    node->updatePosition(node->pos() + QPointF(0.0, deltaY), Config::NodeMove::Relayout);
    y += rect.height() + spacing;
  }
}

// ==========================================================================================================
// Context menu stuff
void Canvas::contextMenuEvent(QGraphicsSceneContextMenuEvent* event)
{
  QGraphicsItem* item = itemAt(event->scenePos(), QTransform());

  // Define menu actions
  auto* menu = new QMenu(parentView());
  menu->setAttribute(Qt::WA_DeleteOnClose);
  menu->setFixedWidth(Config::MENU_WIDTH);

  QSignalBlocker blocker(this);
  QList<NodeItem*> items = selectedNodes();
  auto* selectedNode = nodeAt(event->scenePos());
  if (selectedNode && !items.contains(selectedNode))
  {
    selectedNode->setSelected(true);
    items << selectedNode;
  }

  QList<Types::AlignmentNode> itemIds = {};
  for (const auto* node : items)
    if (node != nullptr)
      itemIds.append(Types::AlignmentNode{node->id(), node->pos()});

  // =============================================
  // First populate the item specific menu
  auto* transition = transitionAt(event->scenePos());
  if (selectedNode)
    createNodeContextMenu(menu, selectedNode, items);
  else if (transition)
    createTransitionContextMenu(menu, items);

  // =============================================
  // Then we populate the common actions
  addSectionLabel(menu, "Edit");

  const auto enabled = (items.size() > 0 || transition);
  QAction* copyAction = menu->addAction(iconFromTheme("edit-copy"), "Copy");
  copyAction->setEnabled(enabled);
  connect(copyAction, &QAction::triggered, this, [this]() { copySelectedItems(nullptr); });

  QAction* pasteAction = menu->addAction(iconFromTheme("edit-paste", true), "Paste");
  const QMimeData* mimeData = QApplication::clipboard()->mimeData();
  pasteAction->setEnabled(mimeData && mimeData->hasFormat(MAKI_CLIPBOARD_MIME));
  connect(pasteAction, &QAction::triggered, [this]() { pasteCopiedItems(); });

  QAction* deleteAction = menu->addAction(iconFromTheme("edit-delete"), "Delete");
  deleteAction->setEnabled(enabled);
  connect(deleteAction, &QAction::triggered, this, [this]() { deleteSelectedItems(); });

  // =============================================
  addSectionLabel(menu, "Visual");

  QAction* forwardAction = menu->addAction(iconFromTheme("object-order-front"), "To front");
  forwardAction->setEnabled(enabled);
  connect(forwardAction, &QAction::triggered, this, [this, items]() {
    const qreal topZLevel = maki::accumulate<qreal>(this->items(), [](qreal maxZ, const QGraphicsItem* item) { return qMax(maxZ, item->zValue()); });
    APPLY_ON_ALL(items, setZValue, topZLevel + 1);
  });

  QAction* backwardAction = menu->addAction(iconFromTheme("object-order-back"), "To back");
  backwardAction->setEnabled(enabled);
  connect(backwardAction, &QAction::triggered, this, [this, items]() {
    const qreal bottomZLevel = maki::accumulate<qreal>(this->items(), [](qreal minZ, const QGraphicsItem* item) { return qMin(minZ, item->zValue()); });
    APPLY_ON_ALL(items, setZValue, bottomZLevel - 1);
  });

  // TODO: Make this a function
  QMenu* labelToggleMenu = menu->addMenu(iconFromTheme("label"), tr("Label visibility"));
  labelToggleMenu->setEnabled(enabled);
  const auto visibleCount = maki::accumulate<int>(items, [](int count, const auto* node) { return count + static_cast<int>(node->isLabelVisible()); });
  const auto iconLabel = visibleCount > (items.size() / 2) ? "view-visible-off" : "view-visible";

  QAction* toggleLabelAction = labelToggleMenu->addAction(iconFromTheme(iconLabel), tr("Toggle label"));
  connect(toggleLabelAction, &QAction::triggered, this,
          [this, itemIds]() { mUndoStack->push(new ToggleLabelCommand(this, itemIds, Config::VisibilityMode::Toggle)); });

  QAction* showLabelAction = labelToggleMenu->addAction(iconFromTheme("view-visible"), tr("Show label"));
  connect(showLabelAction, &QAction::triggered, this,
          [this, itemIds]() { mUndoStack->push(new ToggleLabelCommand(this, itemIds, Config::VisibilityMode::ForceVisible)); });

  QAction* hideLabelAction = labelToggleMenu->addAction(iconFromTheme("view-visible-off"), tr("Hide label"));
  connect(hideLabelAction, &QAction::triggered, this,
          [this, itemIds]() { mUndoStack->push(new ToggleLabelCommand(this, itemIds, Config::VisibilityMode::ForceInvisible)); });

  QMenu* alignMenu = menu->addMenu(iconFromTheme("align-on-canvas"), tr("Align"));
  createAlignMenu(alignMenu, itemIds);

  // Execute the menu at the mouse cursor's position
  menu->popup(event->screenPos());
}

void Canvas::createNodeContextMenu(QMenu* menu, NodeItem* node, const QList<NodeItem*>& items)
{
}

void Canvas::createTransitionContextMenu(QMenu* menu, const QList<NodeItem*>& items)
{
}

void Canvas::deleteSelectedItems()
{
  const QList<QGraphicsItem*> selected = selectedItems();

  QVector<NodeSaveInfo> nodesToDelete;
  QVector<TransitionSaveInfo> transitionsToDelete;

  QSet<QString> deletedNodeIds;
  QSet<QString> deletedTransitionIds;

  std::function<std::shared_ptr<NodeSaveInfo>(const NodeSaveInfo& info)> copyAll;
  copyAll = [&](const NodeSaveInfo& info) {
    NodeSaveInfo toReturn = info;
    toReturn.clearChildren();

    LOG_DEBUG("Copying node {} at ({} x {})", toReturn.getnodeId(), toReturn.getposition().x(), toReturn.getposition().y());
    for (const auto& child : info.getchildren())
    {
      auto childInfo = std::dynamic_pointer_cast<NodeSaveInfo>(child);
      if (childInfo)
        toReturn.addChild(copyAll(*childInfo));
    }

    return std::make_shared<NodeSaveInfo>(toReturn);
  };

  // --------------------------------------------------------------------------
  // First collect the root nodes that should be deleted.
  //
  // If both a parent and its child are selected, only store the parent because
  // removing/restoring the parent already recursively handles its children.
  for (QGraphicsItem* item : selected)
  {
    if (!item || item->type() != NodeItem::Type)
      continue;

    auto* node = static_cast<NodeItem*>(item);
    auto* parent = static_cast<NodeItem*>(node->parentNode());

    if (parent && parent->isSelected())
      continue;

    nodesToDelete.push_back(*copyAll(node->saveInfo()));
  }

  // --------------------------------------------------------------------------
  // Collect the IDs of every node that will disappear, including children.
  //
  // This is important because transitions can be connected to a child of a
  // selected parent even though that child was not explicitly selected.
  std::function<void(const NodeSaveInfo&)> collectNodeIds;
  collectNodeIds = [&](const NodeSaveInfo& nodeInfo) {
    deletedNodeIds.insert(nodeInfo.getid());

    for (const auto& child : nodeInfo.getchildren())
    {
      auto childInfo = std::dynamic_pointer_cast<NodeSaveInfo>(child);
      if (childInfo)
        collectNodeIds(*childInfo);
    }
  };

  for (const auto& nodeInfo : nodesToDelete)
    collectNodeIds(nodeInfo);

  // --------------------------------------------------------------------------
  // Collect every transition connected to any node that will disappear.
  //
  // Use the transition ID set to avoid duplicates, e.g. A -> B where both
  // A and B are being deleted.
  for (const QString& nodeId : deletedNodeIds)
  {
    LOG_DEBUG("Will delete: {}", nodeId);
    for (const auto& transitionInfo : transitionsOfNode(nodeId))
    {
      if (deletedTransitionIds.contains(transitionInfo.getid()))
        continue;

      deletedTransitionIds.insert(transitionInfo.getid());
      transitionsToDelete.push_back(transitionInfo);
    }
  }

  // --------------------------------------------------------------------------
  // Also collect explicitly selected transitions that are unrelated to any
  // deleted node.
  for (QGraphicsItem* item : selected)
  {
    if (!item || item->type() != TransitionItem::Type)
      continue;

    const auto* transition = static_cast<TransitionItem*>(item);
    const auto info = transition->saveInfo();

    if (deletedTransitionIds.contains(info.getid()))
      continue;

    deletedTransitionIds.insert(info.getid());
    transitionsToDelete.push_back(info);
  }

  // Nothing to do.
  if (nodesToDelete.isEmpty() && transitionsToDelete.isEmpty())
    return;

  // --------------------------------------------------------------------------
  // One user operation = one undo command.
  undoStack()->push(new BatchRemoveCommand(this, nodesToDelete, transitionsToDelete));
}

void Canvas::renameSelectedNode()
{
  if (selectedNodes().isEmpty())
    return;

  auto* firstNode = selectedNodes().at(0);
  if (firstNode)
    firstNode->renameNode();
}

QVector<TransitionSaveInfo> Canvas::transitionsOfNode(const QString& nodeId)
{
  return {};
}

QVector<QGraphicsItem*> Canvas::cleanTransitionsOfNode(const QString& nodeId)
{
  // Do nothing
  return {};
}

bool Canvas::isDescendantOf(const NodeItem* node, const NodeItem* parent, const QString& subFlowId) const
{
  if (!node || !parent)
    return false;

  for (auto* current = node->parentNode(); current; current = current->parentNode())
    if (current == parent)
    {
      // LOG_INFO("  is {} DescendantOf: {} - {} vs {}", node->nodeId(), current->nodeId(), node->parentSubFlow(), subFlowId);
      if (subFlowId.isEmpty() || node->parentSubFlow() == subFlowId)
        return true;
    }

  return false;
}

void Canvas::onSubFlowCollapsed(NodeItem* node, const QString& subflowId, bool collapsed)
{
}

void Canvas::onNodeGeometryChanged(NodeItem* node, const QRectF& oldRect)
{
}

void Canvas::onNodeMoved(NodeItem* node, bool done)
{
  if (!node)
    return;

  if (selectedNodes().size() > 1)
    return;

  if (TransitionItem* transition = transitionAt(node->sceneBoundingRect(), node))
  {
    if (!canAddTransition(node, node->getPort(Types::Port::OUT)))
      return;

    updateCapabilityDropPreview(node->sceneBoundingRect(), node);
    if (done)
      insertNodeOnTransition(transition, node);
  }
  else
  {
    clearSelection();
  }
}

QVector<QGraphicsItem*> Canvas::removeNode(NodeItem* node)
{
  if (!node)
    return {};

  removeItem(node);

  // Clear any potential callback
  node->nodeModified = nullptr;
  node->flowAdded = nullptr;
  node->nodeMoved = nullptr;
  node->geometryChanged = nullptr;
  node->nodeHovered = nullptr;
  node->focusOn = nullptr;
  node->subflowCollapsed = nullptr;
  node->nodeControlRequested = nullptr;

  LOG_DEBUG("Removing node: {}", node->id());

  QVector<QGraphicsItem*> itemsToRemove = {node};

  for (const auto& flow : node->flows())
  {
    node->deleteFlow(flow->id());
    emit flowRemoved(flow->id(), node->id());
  }

  auto parent = node->parentNode();
  if (parent)
    parent->childRemoved(node);

  itemsToRemove += cleanTransitionsOfNode(node->id());

  auto toDelete = node->children();
  for (NodeItem* child : toDelete)
    itemsToRemove += removeNode(child);  // Do not create undo for children

  mSelectedNodes.removeAll(node);

  emit nodeRemoved(this, node->id(), parent ? parent->id() : "");

  // Since this function can be called in loops or recusively, we do not perform the deletion of the pointer.
  // Deletion is the responsibility of the outer caller
  return itemsToRemove;
}

void Canvas::selectAll()
{
  for (auto* item : items())
  {
    if (!item || item->type() != NodeItem::Type)
      continue;

    item->setSelected(true);
  }
}

bool Canvas::isParentSelected(NodeItem* node)
{
  if (auto parent = qgraphicsitem_cast<NodeItem*>(node->parentNode()))
    return parent->isSelected() || isParentSelected(parent);

  return false;
}

void Canvas::copySelectedItems(NodeItem* clickedNode)
{
  QList<CopiedNode> copiedNodes;

  const QPointF mousePosition = parentView()->mapToScene(parentView()->mapFromGlobal(QCursor::pos()));
  auto copyNode = [&](const NodeItem* node) {
    if (!node)
      return;

    auto info = SaveInfo::instance().getNodeWithId(node->id());
    if (!info)
    {
      LOG_WARNING("Cannot copy unknown node {}", node->id());
      return;
    }

    copiedNodes.append({*info, mousePosition - info->getposition()});
  };

  if (clickedNode)
  {
    copyNode(clickedNode);
  }
  else
  {
    for (QGraphicsItem* item : selectedItems())
    {
      auto* node = qgraphicsitem_cast<NodeItem*>(item);
      if (!node || isParentSelected(node))
        continue;

      copyNode(node);
    }
  }

  if (copiedNodes.isEmpty())
    return;

  QByteArray data;
  QDataStream out(&data, QIODevice::WriteOnly);
  out.setVersion(QDataStream::Qt_6_0);
  out << copiedNodes;

  auto* mimeData = new QMimeData();
  mimeData->setData(MAKI_CLIPBOARD_MIME, data);

  QJsonArray text;
  for (const auto& copy : copiedNodes)
    text.append(copy.toJson());

  mimeData->setText(QJsonDocument(text).toJson(QJsonDocument::Indented));

  QApplication::clipboard()->setMimeData(mimeData);
}

void Canvas::pasteCopiedItems(const QPointF& mousePosition, NodeItem* parentNode, const QList<CopiedNode>& copiedNodes, bool absolute)
{
  const QString parentId = parentNode ? parentNode->id() : QString{};

  // Resolve the parent position from the document.
  QPointF parentPosition;
  if (parentNode)
  {
    auto parentInfo = SaveInfo::instance().getNodeWithId(parentId);
    if (!parentInfo)
      return;

    parentPosition = parentInfo->getposition();
  }

  // Make a macro so they are all added as one command
  undoStack()->beginMacro("Node paste");
  for (const auto& copy : copiedNodes)
  {
    const QPointF position = absolute ? mousePosition - copy.posRelativeToMouse : parentPosition + (copy.info.getposition() - copy.posRelativeToMouse);

    // Deep-copy the entire model subtree, including internal references and newly generated IDs.
    NodeSaveInfo info = DocumentCloner::cloneNodeForPaste(copy.info, parentId, position);

    // The command modifies the document.
    // The NodeAdded event creates the graphics later.
    undoStack()->push(new AddNodeCommand(this, info, Config::NodeCreation::Pasting));
  }
  undoStack()->endMacro();
}

void Canvas::pasteCopiedItems()
{
  const QMimeData* mimeData = QApplication::clipboard()->mimeData();
  if (!mimeData || !mimeData->hasFormat(MAKI_CLIPBOARD_MIME))
    return;

  QByteArray data = mimeData->data(MAKI_CLIPBOARD_MIME);

  QList<CopiedNode> copiedNodes;
  QDataStream in(&data, QIODevice::ReadOnly);
  in.setVersion(QDataStream::Qt_6_0);
  in >> copiedNodes;

  if (copiedNodes.isEmpty())
    return;

  const QPointF mousePosition = parentView()->mapToScene(parentView()->mapFromGlobal(QCursor::pos()));

  NodeItem* parentNode = nullptr;
  QGraphicsItem* item = itemAt(mousePosition, QTransform());
  if (item && item->type() == NodeItem::Type)
  {
    parentNode = static_cast<NodeItem*>(item);

    if (!parentNode->acceptDrops())
      return;
  }

  pasteCopiedItems(mousePosition, parentNode, copiedNodes, true);
}

void Canvas::clearCanvas()
{
  QVector<QGraphicsItem*> toRemove = {};
  QList<QGraphicsItem*> itemsList = items();
  for (QGraphicsItem* item : itemsList)
  {
    if (!item)
      continue;

    if (auto* node = qgraphicsitem_cast<NodeItem*>(item))
    {
      if (node->parentNode())
        continue;

      toRemove += removeNode(node);
    }
    else if (auto* transition = qgraphicsitem_cast<TransitionItem*>(item))
    {
      removeTransition(transition);
      toRemove += item;
    }
  }

  QTimer::singleShot(0, this, [toRemove]() {
    for (QGraphicsItem* item : toRemove)
      if (item)
        delete item;
  });

  LOG_DEBUG("Number of items after clearCanvas: {}", items().size());
}

void Canvas::selectNode(NodeItem* node, bool select)
{
  if (node)
  {
    node->setSelected(select);
    if (select)
      node->dismissHighlight();

    emit nodeSelected(node->id(), select);
  }
  else
  {
    emit nodeSelected("", select);
  }
}

void Canvas::clearNodeControls()
{
  for (QGraphicsItem* item : items())
    if (auto node = qgraphicsitem_cast<NodeItem*>(item))
      node->hideControl();
}

void Canvas::clearSelectedNodes()
{
  for (QGraphicsItem* item : selectedItems())
    if (auto* node = qgraphicsitem_cast<NodeItem*>(item))
      selectNode(node, false);

  clearSelection();

  selectNode(nullptr, false);
}

VoidResult Canvas::loadFromSave(const SaveInfo& info)
{
  // Clear the canvas before repopulating
  clearCanvas();

  // Make sure old undo commands are not attempted in this fresh canvas
  undoStack()->clear();

  // Reset canvas
  auto canvasInfo = info.canvasInfo(id());
  parentView()->zoom(canvasInfo.scale() / parentView()->getScale());
  parentView()->setScale(canvasInfo.scale());
  parentView()->centerOn(canvasInfo.center());

  LOG_DEBUG("Loading canvas from save with {} nodes", info.getnodes().size());

  return loadFromSave(info.getnodes());
}

VoidResult Canvas::loadFromSave(const QVector<std::shared_ptr<INode>>& nodes)
{
  for (const auto& inode : nodes)
  {
    auto info = std::dynamic_pointer_cast<NodeSaveInfo>(inode);
    if (!info)
      continue;

    // Only process roots at this level; materializeNode() handles descendants recursively.
    if (!info->getparentId().isEmpty())
      continue;

    // Structural nodes do not have parents
    if (!materializeNode(info, nullptr, Config::NodeCreation::Loading))
      return VoidResult::Failed("Failed to materialize node {}", info->getid());
  }

  return VoidResult();
}

CanvasView* Canvas::parentView() const
{
  return qobject_cast<CanvasView*>(parent());
}

void Canvas::moveNodeTo(const QString& nodeId, const QPointF& position)
{
  auto node = findNodeWithId(nodeId);
  if (!node)
    return;

  node->updatePosition(position);
}

void Canvas::setNodeSize(const QString& nodeId, const QSizeF& size)
{
  auto node = findNodeWithId(nodeId);
  if (!node)
    return;

  node->applySize(size);
}

// ====================================================================================
// Undo commands
void Canvas::materializeTransition(std::shared_ptr<TransitionSaveInfo> info)
{
  const auto* exists = findTransitionWithId(info->getid());
  if (exists)
    return;

  auto source = findNodeWithId(info->getsrcId());
  if (!source)
  {
    LOG_WARNING("Source {} does not exist", info->getsrcId());
    return;
  }

  auto destination = findNodeWithId(info->getdstId());
  if (!destination)
  {
    LOG_WARNING("Destination {} does not exist", info->getdstId());
    return;
  }

  auto transition = new TransitionItem(info);
  transition->setStart(info->getsrcId(), info->srcPoint(), info->srcShift(), info->srcPort(), info->srcPortSubFlow());
  transition->setEnd(info->getdstId(), info->dstPoint(), info->dstShift(), info->dstPort(), info->dstPortSubFlow());

  addTransition(transition);
  addItem(transition);

  transition->done(source, destination);
}

void Canvas::reparentNode(const QString& nodeId, const QString& parentId, const QString& subflow)
{
  NodeItem* node = findNodeWithId(nodeId);
  if (!node)
    return;

  NodeItem* newParent = nullptr;
  if (!parentId.isEmpty())
  {
    newParent = findNodeWithId(parentId);
    if (!newParent)
    {
      LOG_WARNING("Cannot reparent node {}: parent {} does not exist", qPrintable(nodeId), qPrintable(parentId));
      return;
    }
  }

  NodeItem* oldParent = node->parentNode();
  // Nothing changed.
  if (oldParent == newParent)
    return;

  // Prevent obvious cycles.
  //
  // You cannot make a node a child of itself, nor a child of one of its
  // descendants.
  if (newParent && (newParent == node || isDescendantOf(newParent, node)))
    return;

  // Remove from old parent.
  if (oldParent)
  {
    oldParent->childRemoved(node);

    // The parent's visual bounds may depend on its children.
    onNodeMoved(oldParent, true);
  }

  // Update child's semantic parent.
  if (newParent)
  {
    node->addParent(newParent, subflow);
    newParent->addChild(node, std::make_shared<NodeSaveInfo>(node->saveInfo()));
    onNodeMoved(newParent, true);
  }
  else
  {
    node->removeParent();
  }

  onNodeMoved(node, true);
}

void Canvas::requestRemoveTransition(TransitionSaveInfo info)
{
}

void Canvas::removeTransition(const TransitionSaveInfo& info)
{
  auto transition = findTransitionWithId(info.getid());
  if (!transition)
    return;

  removeTransition(transition);
  delete transition;
}

QString Canvas::requestCreateNode(NodeSaveInfo info, Config::NodeCreation creation)
{
  return QString();
}

void Canvas::requestCreateTransition(TransitionSaveInfo info)
{
}

NodeItem* Canvas::materializeNode(const std::shared_ptr<NodeSaveInfo>& modelInfo, NodeItem* parent, Config::NodeCreation creation)
{
  if (!modelInfo)
    return nullptr;

  // Different events may refer to the same node.
  if (auto* existing = findNodeWithId(modelInfo->getid()))
    return existing;

  auto config = getNodeConfig(modelInfo->getnodeId());

  if (!config || config->libraryType != type())
    return nullptr;

  const auto parentId = modelInfo->getparentId();
  if (!parentId.isEmpty() && !parent)
  {
    LOG_DEBUG("Could not create node: {} parent {} expected", modelInfo->getid(), parentId);
    return nullptr;
  }

  // Transitional safety measure:
  // NodeItem still mutates its NodeSaveInfo in its constructor.
  // Therefore, do not give it the document-owned pointer yet.
  auto visualInfo = std::make_shared<NodeSaveInfo>(*modelInfo);

  NodeItem* node = NodeFactory::create(modelInfo->getid(), visualInfo, modelInfo->getposition(), config, type());
  if (!node)
    return nullptr;

  // Establish graphical relationships only.
  if (parent)
  {
    parent->addChild(node, visualInfo);
    node->addParent(parent, modelInfo->getParentSubFlow());
  }

  // Preserve the existing canvas callbacks.
  node->nodeModified = [this](NodeItem* item) { selectNode(item, true); };
  node->flowAdded = [this](PFlow flow, NodeItem* owner) { addedItemFlow(flow, owner); };
  node->nodeMoved = [this](NodeItem* item, bool done) { onNodeMoved(item, done); };
  node->geometryChanged = [this](NodeItem* item, const QRectF& oldRect) { onNodeGeometryChanged(item, oldRect); };
  node->nodeHovered = [this](NodeItem* item, bool entered) { onNodeHovered(item, entered); };
  node->focusOn = [this](NodeItem* item, const QString& nodeId, const QString& flowId, int type) { onNodeFocusOn(item, nodeId, flowId, type); };
  node->subflowCollapsed = [this](NodeItem* item, const QString& subflowId, bool collapsed) { onSubFlowCollapsed(item, subflowId, collapsed); };
  node->nodeControlRequested = [this](NodeItem* item, const QPointF& scenePos, maki::ControlWidget* control) {
    onNodeControlRequested(item, scenePos, control);
  };

  addItem(node);

  // The model already contains the parent-child relationship.
  addedItemNode(node, visualInfo);

  // Recreate the visual subtree from document-owned data.
  for (const auto& child : modelInfo->getchildren())
  {
    auto childInfo = std::dynamic_pointer_cast<NodeSaveInfo>(child);
    if (childInfo)
      materializeNode(childInfo, node, creation);
  }

  // Recreate visual flow objects.
  for (const auto& flow : modelInfo->getflows())
  {
    auto flowInfo = std::dynamic_pointer_cast<FlowSaveInfo>(flow);

    if (flowInfo)
      node->createFlow(flowInfo);
  }

  node->start();

  // On node drop, we must fix the node position after starting
  if (creation == Config::NodeCreation::Dropping)
  {
    const auto delta = modelInfo->getposition() - node->sceneAlignRect().center();
    node->updatePosition(node->pos() + delta, Config::NodeMove::Relayout);
  }

  nodeStarted(node);

  // No automatic selection here.
  // Every canvas showing this node will call this function.

  return node;
}

void Canvas::requestRemoveNode(NodeSaveInfo info)
{
}

void Canvas::removeNode(const NodeSaveInfo& info)
{
  auto node = findNodeWithId(info.getid());
  if (!node)
  {
    LOG_DEBUG("Could not find node with id: {}", info.getid());
    return;
  }

  auto toRemove = removeNode(node);

  // Delete children before parents (important if parent owns child QGraphicsItems)
  for (int i = toRemove.size() - 1; i >= 0; --i)
  {
    if (const auto* removedNode = qgraphicsitem_cast<NodeItem*>(toRemove[i]))
      LOG_DEBUG("Deleting: {}, has parent: {}", removedNode->id(), removedNode->parentNode() != nullptr);

    delete toRemove[i];
  }
}

// ====================================================================================
std::shared_ptr<NodeConfig> Canvas::getNodeConfig(const QString& key) const
{
  return ConfigurationTable::instance().get(key);
}

void Canvas::nodeStarted(NodeItem* node)
{
}

void Canvas::addedItemNode(NodeItem* node, std::shared_ptr<NodeSaveInfo> /* info */)
{
  emit nodeAdded(this, node);
}

void Canvas::addedItemFlow(PFlow flow, NodeItem* node)
{
  emit flowAdded(flow->id(), node->id());
}

void Canvas::onNodeHovered(NodeItem* node, bool entered)
{
  if (entered)
  {
    if (type() != Types::LibraryTypes::STRUCTURAL)
      return;

    if (!node || node->hasControl())
      return;

    if (node->nodeType() != ConfigKeys::TASK_NODE)
      return;

    auto* control = TaskNodeMenu::create(parentView());
    connect(control, &TaskNodeMenu::openMainFlowRequested, this, [this, node] {
      LOG_DEBUG("Opening main flow 0");
      auto mainFlow = maki::findBy(node->flows(), &Flow::name, Constants::MAIN_FLOW);
      if (mainFlow)
      {
        LOG_DEBUG("Opening main flow");
        emit openFlow((*mainFlow)->config(), node->id(), maki::FocusProperties::internal());
      }
    });
    connect(control, &maki::ControlWidget::activated, this, [this, control] { emit controlCreated(control); });
    connect(control, &maki::ControlWidget::dismissed, this, [this, control] { emit controlDismissed(control); });
    connect(control, &TaskNodeMenu::addFlowRequested, this, [this, nodeId = node->id()] { emit createEvent(nodeId); });
    connect(control, &TaskNodeMenu::addVerificationProperty, this, [this, nodeId = node->id()] { emit createVerificationProperty(nodeId); });

    node->showControls(control, ControlProperties{
                                  .fadingMode = ControlProperties::FadingMode::FadesWithDelay,
                                  .position = Config::ControlPosition::Right,
                                });
  }
  else
  {
    node->hideControlOfType<TaskNodeMenu>();
  }
}

void Canvas::onNodeFocusOn(NodeItem* node, const QString& nodeId, const QString& flowId, int type)
{
  if (type == Flow::Type)
    emit focusOn("", flowId, maki::FocusProperties::internal());
  else if (type == NodeItem::Type)
    emit focusOn(nodeId, flowId, maki::FocusProperties::internal());
}

void Canvas::onNodeControlRequested(NodeItem* node, const QPointF& scenePos, maki::ControlWidget* control)
{
  if (!node || !control)
    return;

  if (auto capSelect = qobject_cast<CapabilitySelector*>(control))
    connect(capSelect, &CapabilitySelector::accepted, this, [this, node](const QStringList& nodes) {
      for (const auto& nodeType : nodes)
        createSuggestedNode(nodeType, node);
    });
  else if (auto flowSelect = qobject_cast<FlowAndCapCallSelector*>(control))
    flowSelect->buildLibraries(SaveInfo::instance().getPossibleCallers(node->id(), Types::ControlTypes::ALL));
  else if (auto capSelect = qobject_cast<CapabilityCallSelector*>(control))
    capSelect->buildLibraries(SaveInfo::instance().getPossibleCallers(node->id(), Types::ControlTypes::AUTO));

  connect(control, &maki::ControlWidget::activated, this, [this, control] { emit controlCreated(control); });
  connect(control, &maki::ControlWidget::dismissed, this, [this, control] { emit controlDismissed(control); });

  // Nodes cannot be parents since they are not qobjects, so the CanvasView must parent the widget
  control->setParent(parentView());
  control->start();
  node->showControls(control, ControlProperties{
                                .fadingMode = ControlProperties::FadingMode::NoFade,
                                .position = Config::ControlPosition::Right,
                              });
}

NodeItem* Canvas::findNodeWithId(const QString& id) const
{
  for (const auto& item : items())
    if (auto* node = qgraphicsitem_cast<NodeItem*>(item); node && node->id() == id)
      return node;

  return nullptr;
}

TransitionItem* Canvas::findTransitionWithId(const QString& id) const
{
  for (const auto& item : items())
  {
    if (item->type() != TransitionItem::Type)
      continue;

    auto transition = static_cast<TransitionItem*>(item);
    if (transition->id() == id)
      return transition;
  }

  return nullptr;
}

qreal Canvas::getScale() const
{
  return parentView()->getScale();
}

QPointF Canvas::getCenter() const
{
  return parentView()->getCenter();
}

void Canvas::focusOnNode(const QString& nodeId, const maki::FocusProperties& properties)
{
  // If no flow id was provided, then we are already in the right canvas, or in the structural canvas
  if (nodeId.isEmpty())
    return;

  auto node = findNodeWithId(nodeId);
  if (!node)
    return;

  const auto focusCallback = [canvas = QPointer<Canvas>(this), nodeId]() {
    if (!canvas || !canvas->parentView())
      return;

    // Retrieve the node again, since this callback might
    // be executed asynchronously.
    if (auto* node = canvas->findNodeWithId(nodeId); node)
      canvas->parentView()->zoomToRect(node->focusRect(), 100);
  };

  if (properties.reason == maki::FocusReason::SIMULATION)
  {
    node->showControls(properties.widget,
                       ControlProperties{
                         .fadingMode = ControlProperties::FadingMode::NoFade,
                         .highlightColor = properties.color,
                         .position = Config::ControlPosition::Top,
                       },
                       focusCallback);
  }
  else if (properties.reason == maki::FocusReason::CLEAR)
  {
    // Make sure the other controls are hidden
    node->hideControl();
    node->dismissHighlight();
  }
  else if (properties.reason == maki::FocusReason::CLEAR_ALL)
  {
    // Make sure the other controls are hidden
    clearFocus();
  }
  else if (properties.reason == maki::FocusReason::VERIFICATION)
  {
    auto verificationValue = maki::Value::createString(Types::VerificationStatusToString(properties.verificationStatus));
    if (auto nodeInfo = SaveInfo::instance().getNodeWithId(nodeId))
      nodeInfo->setProperty("status", verificationValue);
  }
  else if (properties.reason != maki::FocusReason::UNKNOWN)
  {
    node->highlight(properties.color, properties.message);
    focusCallback();
  }
}

void Canvas::clearFocus()
{
  for (auto* item : items())
    if (auto* nodeItem = qgraphicsitem_cast<NodeItem*>(item); nodeItem)
    {
      nodeItem->hideControl();
      nodeItem->dismissHighlight();
    }
}

void Canvas::clearFocusImmediately()
{
  // Snapshot proxies first; some have already been scheduled for deleteLater.
  QList<QPointer<CanvasControlWidget>> proxies;
  for (auto* item : items())
    if (auto* proxy = dynamic_cast<CanvasControlWidget*>(item))
      proxies.append(QPointer<CanvasControlWidget>(proxy));

  for (auto* item : items())
    if (auto* node = qgraphicsitem_cast<NodeItem*>(item))
    {
      node->dismissControl();
      node->dismissHighlight();
    }

  for (const auto& proxy : proxies)
    if (proxy)
      delete proxy.data();
}

void Canvas::onRemoveNode(const QString& flowId, const QString& nodeId)
{
}

// ==========================================================================================
// Flow
void Canvas::onFlowSelected(const QString& flowId, const QString& nodeId)
{
  const auto* node = findNodeWithId(nodeId);
  if (!node)
  {
    LOG_WARNING("Flow {} is not tied to any nodes ({})", flowId, nodeId);
    return;
  }

  auto flow = node->getFlow(flowId);
  if (flow)
    emit openFlow(flow->config(), node->id(), maki::FocusProperties::internal());
}

void Canvas::onFlowRemoved(const QString& flowId, const QString& nodeId)
{
  auto node = findNodeWithId(nodeId);
  if (!node)
  {
    LOG_WARNING("Flow is not tied to any nodes");
    return;
  }

  auto flow = node->getFlow(flowId);
  if (flow && flow->name() == Constants::MAIN_FLOW)
  {
    NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "{}", tr("Cannot remove the main flow"));
    return;
  }
  node->deleteFlow(flowId);
  emit flowRemoved(flowId, node->id());
}

void Canvas::themeChanged()
{
  for (QGraphicsItem* item : items())
  {
    if (item->type() == TransitionItem::Type)
      qgraphicsitem_cast<TransitionItem*>(item)->updatePath();

    item->update();
  }
}

void Canvas::settingsChanged(const AppearanceSettings& appearance)
{
  for (QGraphicsItem* item : items())
  {
    if (item->type() == NodeItem::Type)
      qgraphicsitem_cast<NodeItem*>(item)->settingsChanged(appearance);

    item->update();
  }
}

NodeItem* Canvas::routingScopeForTransition(const TransitionItem* transition) const
{
  if (!transition)
    return nullptr;

  auto* source = transition->source();
  const auto* destination = transition->destination();

  if (!source || !destination)
    return nullptr;

  const auto storage = transition->storage();

  auto* sourceParent = source->parentNode();
  auto* destinationParent = destination->parentNode();

  // Empty subflow:
  //
  // Repeat.IN -> Repeat.OUT
  if (source == destination && storage->srcPort() == Types::Port::IN && storage->dstPort() == Types::Port::OUT)
    return source;

  // Child -> child in the same subflow.
  if (sourceParent && sourceParent == destinationParent)
    return sourceParent;

  // Repeat.IN -> child
  if (destinationParent && source == destinationParent && storage->srcPort() == Types::Port::IN)
    return destinationParent;

  // Child -> Repeat.OUT / ERROR / ABORT
  const bool subFlowExit = storage->dstPort() == Types::Port::OUT || storage->dstPort() == Types::Port::ERROR || storage->dstPort() == Types::Port::ABORT;

  if (sourceParent && destination == sourceParent && subFlowExit)
    return sourceParent;

  // Root-level transition.
  return nullptr;
}

QList<NodeItem*> Canvas::nodesInRoutingScope(NodeItem* scope) const
{
  QList<NodeItem*> result;

  for (const auto& item : items())
    if (auto node = qgraphicsitem_cast<NodeItem*>(item); node && node->parentNode() == scope)
      result.append(node);

  return result;
}

void Canvas::autoRoute(const QList<TransitionItem*>& transitions)
{
  return;

  if (!router())
    return;

  if (transitions.isEmpty())
    return;

  QHash<NodeItem*, QList<TransitionItem*>> groups;

  for (auto* transition : transitions)
  {
    if (!transition)
      continue;

    NodeItem* scope = routingScopeForTransition(transition);

    groups[scope].append(transition);
  }

  for (auto it = groups.begin(); it != groups.end(); ++it)
  {
    NodeItem* scope = it.key();
    const auto scopedTransitions = it.value();

    const auto scopedNodes = nodesInRoutingScope(scope);

    const auto paths = router()->route(scopedNodes, scopedTransitions);

    for (auto* transition : scopedTransitions)
      if (paths.contains(transition))
        transition->updatePath(paths.value(transition));
  }
}

void Canvas::suggestCapability(NodeItem* node)
{
}

void Canvas::suggestedNodes(NodeItem* node, QStringList consumers, QStringList producers)
{
  mSuggestionSourceNode = node;
  auto* menu = SuggestionMenu::create(parentView());
  menu->setSuggestions(consumers, producers);
  connect(menu, &SuggestionMenu::accepted, this, [this](const QStringList& selected) {
    QTimer::singleShot(0, this, [this, selected]() {
      if (!mSuggestionSourceNode)
        return;

      for (const auto& nodeType : selected)
        createSuggestedNode(nodeType, mSuggestionSourceNode);
    });
  });
  node->parentNode()->showControls(menu, ControlProperties{
                                           .fadingMode = ControlProperties::FadingMode::Fading,
                                           .position = Config::ControlPosition::Right,
                                         });
}

void Canvas::createSuggestedNode(const QString& nodeType, NodeItem* sourceNode)
{
  LOG_DEBUG("createSuggestedNode: {}", nodeType);
  if (!sourceNode)
    return;

  const auto config = getNodeConfig(nodeType);
  if (!config)
  {
    LOG_WARNING("Cannot create suggested node '{}': configuration not found", nodeType);
    return;
  }

  NodeSaveInfo info(*config);
  QPointF position = sourceNode->sceneBoundingRect().topRight();

  // If the source is inside another structural node, the suggested node
  // should normally be inserted into that same parent.
  info.setId(QUuid::createUuid().toString());
  info.setPosition(position);
  if (sourceNode->parentNode())
    info.setParentId(sourceNode->parentNode()->id());
  else
    info.setParentId(sourceNode->id());

  LOG_DEBUG("Adding node {} with parent: {}", nodeType, info.getparentId());
  undoStack()->push(new AddNodeCommand(this, info, Config::NodeCreation::Populating));
}

std::pair<NodeItem*, PFlow> Canvas::getFlow(const QString& flowId) const
{
  for (const auto& item : items())
    if (auto node = qgraphicsitem_cast<NodeItem*>(item); node)
    {
      const auto flow = node->getFlow(flowId);
      if (flow)
        return std::make_pair(node, flow);
    }

  return std::make_pair(nullptr, nullptr);
}

PFlow Canvas::getFlowWithNode(const QString& nodeId) const
{
  for (auto* item : items())
  {
    const auto* node = qgraphicsitem_cast<NodeItem*>(item);
    if (!node)
      continue;

    for (const auto& flow : node->flows())
    {
      const auto nodes = flow->getNodes();
      const auto containsNode = std::any_of(nodes.cbegin(), nodes.cend(), [&nodeId](const auto& bnode) { return bnode->getid() == nodeId; });
      if (containsNode)
        return flow;
    }
  }

  return nullptr;
}

maki::EditorWorkspace* Canvas::canvasTabWidget() const
{
  for (QObject* current = parentView(); current; current = current->parent())
    if (auto* tabWidget = qobject_cast<maki::EditorWorkspace*>(current))
      return tabWidget;

  return nullptr;
}

Canvas* Canvas::requestNewFlow(const QString& nodeId)
{
  emit openFlow(nullptr, nodeId, maki::FocusProperties::internal());

  // Get the new flow
  if (auto* tabWidget = canvasTabWidget(); tabWidget)
  {
    if (auto* newView = qobject_cast<CanvasView*>(tabWidget->activeEditor()); newView)
      if (auto* canvas = qobject_cast<BehaviourCanvas*>(newView->scene()); canvas)
        return canvas;
  }

  return nullptr;
}

void Canvas::centerOnNodes()
{
  if (!parentView())
    return;

  QRectF bounds;
  bool first = true;
  for (const auto* item : items())
  {
    if (!item || item->type() != NodeItem::Type)
      continue;

    const QRectF nodeBounds = item->sceneBoundingRect();
    if (first)
    {
      bounds = nodeBounds;
      first = false;
    }
    else
    {
      bounds = bounds.united(nodeBounds);
    }
  }

  if (parentView())
    parentView()->zoomToRect(bounds, 40);
}
