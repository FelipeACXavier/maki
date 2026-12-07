#pragma once

#include "canvas.h"
#include "elements/transition.h"

/**
 * @class BehaviourCanvas
 * @brief A specialized canvas for managing and displaying behavior-related nodes.
 *
 * This class extends the `Canvas` class and provides functionality specific to
 * handling behavior-related nodes in the system. It interacts with a single `Flow` object
 * and utilizes storage and configuration data.
 */
class BehaviourCanvas : public Canvas
{
  Q_OBJECT
public:
  /**
   * @brief Constructs a BehaviourCanvas object.
   *
   * @param flow A pointer to the Flow object associated with this canvas.
   * @param storage A shared pointer to the SaveInfo object for managing storage.
   * @param configTable A shared pointer to the ConfigurationTable for configuration data.
   * @param parent An optional QObject parent for this canvas.
   */
  explicit BehaviourCanvas(std::shared_ptr<FlowSaveInfo> flow, const QString& flowOwner, std::shared_ptr<EdgeRouter> router, QObject* parent = nullptr);
  ~BehaviourCanvas();

  /**
   * @brief Retrieves the type of library associated with this canvas.
   *
   * @return The library type as a value of `Types::LibraryTypes`.
   */
  virtual Types::LibraryTypes type() const override;

  PFlow flow() const;

  void nodeStarted(NodeItem* node) override;

  QString requestCreateNode(NodeSaveInfo info, Config::NodeCreation creation) override;
  void requestRemoveNode(NodeSaveInfo info) override;

  void requestCreateTransition(TransitionSaveInfo info) override;
  void requestRemoveTransition(TransitionSaveInfo info) override;

  /**
   * @brief Populates the canvas with a given flow.
   *
   * @param flow Pointer to the flow to populate.
   */
  void populate(const FlowSaveInfo& flow);

  /**
   * @brief Checkes whether it is possible to add a new trasition to a node
   * @param node A pointer to the node of interest
   * @return True if the node allows more transitions, and false otherwise.
   */
  bool canAddTransition(NodeItem* node, PortItem* port) const override;

  /**
   * @brief Gets the next transition configuration for a given node
   *
   * This method assumes the caller already called canAddTransition
   * @param node A pointer to the node of interest
   *
   * @return The TransitionConfig object of the next allowed transition
   */
  TransitionConfig nextTransition(NodeItem* node) const override;

  /**
   * @brief Remove all transitions to and from a node with id nodeId
   */
  QVector<QGraphicsItem*> cleanTransitionsOfNode(const QString& nodeId) override;

  QVector<TransitionSaveInfo> transitionsOfNode(const QString& nodeId) override;

  /**
   * @brief Add the TransitionItem to the Flow managed by this Canvas
   */
  void addTransition(TransitionItem* transition) override;

  /**
   * @brief Removed the TransitionItem from the Flow managed by this Canvas
   */
  void removeTransition(TransitionItem* transition) override;

  /**
   * @brief Callback triggered whenever a node moves significantly
   */
  void onNodeMoved(NodeItem* node, bool done) override;

  void onNodeGeometryChanged(NodeItem* node, const QRectF& oldRect) override;

  void ensureMinimumSpacing(const QString& nodeId, bool reroute = true) override;

protected:
  PFlow mFlow;

  /**
   * @brief Deletes the Flow managed by this Canvas. This should not be called if the Flow is created by a NodeItem.
   */
  void cleanFlow();

  bool insertDroppedNodeOnTransition(TransitionItem* transition, NodeSaveInfo info) override;
  bool insertNodeOnTransition(TransitionItem* transition, NodeItem* node) override;

  void onSubFlowCollapsed(NodeItem* node, const QString& subflowId, bool collapsed) override;

  void createNodeContextMenu(QMenu* menu, NodeItem* node, const QList<NodeItem*>& items) override;

private:
  /**
   * @brief A pointer to the Flow object associated with this canvas.
   */
  const QString mOwner;
  bool mResolvingSpacing = false;

  TransitionSaveInfo makeTransitionInfo(const QString& sourceId, const QString& destinationId, const QString& event, const QString& label) const;

  QList<NodeItem*> getNeighboursOf(const NodeItem* node, int depth = -1) const;
  NodeItem* insertionParentForTransition(const TransitionItem* transition) const;
  QPointF transitionPortAnchor(NodeItem* node, Types::Port port, const QPointF& fallback) const;
  void pushConnectedNodes(NodeItem* source, qreal deltaX);
  bool sameLayoutScope(const NodeItem* lhs, const NodeItem* rhs) const;
};
