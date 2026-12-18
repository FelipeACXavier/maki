#pragma once

#include <QMap>
#include <QPixmap>
#include <QPointF>
#include <QString>
#include <QVariant>
#include <QVector>

#include "config.h"
#include "plugin/idocument.h"

// Single header for the document stuff
#include "canvas_info.h"
#include "document_event.h"
#include "event_dispatcher.h"
#include "flow_info.h"
#include "mission_parameter.h"
#include "node_info.h"
#include "property_info.h"
#include "transition_info.h"

/**
 * @brief Represents a save information object that implements IDocument.
 */
class SaveInfo : public IDocument
{
public:
  static SaveInfo& instance();

  /**
   * @brief Default constructor.
   */
  SaveInfo() = default;

  QVector<CanvasSaveInfo> canvasesInfo() const;
  /**
   * @brief Get the canvas save info.
   *
   * @return CanvasSaveInfo The canvas save info.
   */
  CanvasSaveInfo canvasInfo(const QString& id) const;

  /**
   * @brief Set the canvas save info.
   *
   * @param info The new canvas save info.
   */
  void setCanvasInfo(const CanvasSaveInfo& info);

  /**
   * @brief Removes the canvas from the document
   *
   * @param canvasId The id of the canvas to be removed
   */
  void removeCanvasInfo(const QString& canvasId);

  void print() const;

  /**
   * @brief Get all nodes.
   *
   * @return QVector<std::shared_ptr<INode>> A vector of shared pointers to INode objects.
   */
  QVector<std::shared_ptr<INode>> getnodes() const override;

  /**
   * @brief Get MAKI's type registry.
   *
   * @return const koda::types::TypeRegistry* A pointer to the type registry
   */
  const koda::types::TypeRegistry* getTypesRegistry() const override;

  /**
   * @brief Get all user defined mission parameters
   *
   * @return QVector<maki::MissionParameter> A vector with the mission parameters
   */
  QVector<const IParameter*> getparameters() const override;
  VoidResult addparameter(const IParameter* parameter) override;

  QVector<maki::MissionParameter> missionParameters() const;

  QVector<std::pair<QString, QString>> getLinkNodes() const;

  void setParameters(const QVector<maki::MissionParameter>& parameters);

  maki::MissionParameter getParameter(int index) const;
  void addParameter(const maki::MissionParameter& parameter);
  void setParameter(int index, const maki::MissionParameter& parameter);
  void removeParameter(const maki::MissionParameter& parameter);

  /**
   * @brief Add a node.
   * @param node The node to add.
   */
  void addNode(std::shared_ptr<NodeSaveInfo> node, Config::NodeCreation creation);

  /**
   * @brief Remove a node.
   * @param node The node to remove.
   */
  void removeNode(const QString& nodeId);

  void reset();

  /**
   * @brief Convert the object to JSON format.
   * @return QJsonObject The JSON representation of the object.
   */
  QJsonObject toJson() const;

  /**
   * @brief Create a SaveInfo object from a JSON object.
   * @param data The JSON data.
   * @return SaveInfo The created SaveInfo object.
   */
  static SaveInfo fromJson(const QJsonObject& data);

  /**
   * @brief Serialize the object to a QDataStream.
   * @param out The output stream.
   * @param info The SaveInfo object to serialize.
   * @return QDataStream& The output stream.
   */
  friend QDataStream& operator<<(QDataStream& out, const SaveInfo& info);

  /**
   * @brief Deserialize the object from a QDataStream.
   * @param in The input stream.
   * @param info The SaveInfo object to deserialize.
   * @return QDataStream& The input stream.
   */
  friend QDataStream& operator>>(QDataStream& in, SaveInfo& info);

  /**
   * @brief Get possible states for a node.
   * @param nodeId The ID of the node.
   * @return QVector<std::shared_ptr<IParameter>> A vector of shared pointers to IParameter objects representing possible states.
   */
  QVector<std::shared_ptr<IParameter>> getPossibleStates(const QString& nodeId) const;

  /**
   * @brief Get possible callers for a node.
   * @param nodeId The ID of the node.
   * @return QVector<std::shared_ptr<NodeSaveInfo>> A vector of shared pointers to NodeSaveInfo objects representing possible callers.
   */
  QVector<std::shared_ptr<NodeSaveInfo>> getPossibleCallers(const QString& nodeId, const Types::ControlTypes type) const;

  /**
   * @brief Get events from a node.
   * @param nodeId The ID of the node.
   * @return QVector<std::shared_ptr<FlowSaveInfo>> A vector of shared pointers to FlowSaveInfo objects representing events.
   */
  QVector<std::shared_ptr<FlowSaveInfo>> getEventsFromNode(const QString& nodeId) const;

  QVector<std::shared_ptr<FlowSaveInfo>> getFlowsFromNode(const QString& nodeId) const;

  /**
   * @brief Get events of a specific type from a node.
   * @param nodeId The ID of the node.
   * @param type The type of event.
   * @return QVector<std::shared_ptr<FlowSaveInfo>> A vector of shared pointers to FlowSaveInfo objects representing events of the specified type.
   */
  QVector<std::shared_ptr<FlowSaveInfo>> getEventsOfTypeFromNode(const QString& nodeId, const QList<Types::CallType>& types) const;

  /**
   * @brief Get an event from a node by name.
   * @param nodeId The ID of the node.
   * @param flowName The name of the event.
   * @return std::shared_ptr<FlowSaveInfo> A shared pointer to FlowSaveInfo object representing the event.
   */
  std::shared_ptr<FlowSaveInfo> getEventFromNode(const QString& nodeId, const QString& flowName) const;

  std::shared_ptr<FlowSaveInfo> getFlowFromNode(const QString& nodeId, const QString& flowName) const;
  std::shared_ptr<FlowSaveInfo> getFlowWithNode(const QString& nodeId) const;
  std::shared_ptr<FlowSaveInfo> getVerificationPropertyWithNode(const QString& nodeId) const;

  /**
   * @brief Get a node by ID.
   * @param nodeId The ID of the node.
   * @return std::shared_ptr<NodeSaveInfo> A shared pointer to NodeSaveInfo object representing the node.
   */
  std::shared_ptr<NodeSaveInfo> getNodeWithId(const QString& nodeId) const;

  /**
   * @brief Get a flow by ID.
   * @param flowId The ID of the flow.
   * @return std::shared_ptr<FlowSaveInfo> A shared pointer to FlowSaveInfo object representing the flow.
   */
  std::shared_ptr<FlowSaveInfo> getFlowWithId(const QString& flowId) const;

  /**
   * @brief Get a transition by ID.
   * @param transitionId The ID of the transition.
   * @return std::shared_ptr<TransitionSaveInfo> A shared pointer to TransitionSaveInfo object representing the transition.
   */
  std::shared_ptr<TransitionSaveInfo> getTransitionWithId(const QString& transitionId) const;

  QVector<std::shared_ptr<FlowSaveInfo>> pipelines() const;

  void addPipeline(std::shared_ptr<FlowSaveInfo> pipeline);
  void removePipeline(std::shared_ptr<FlowSaveInfo> pipeline);

  bool taskHasCapability(const QString& taskId, const QString& capabilityId) const;

  void setScheduler(std::shared_ptr<EventDispatcher<DocumentEvent>> scheduler);
  void publish(const DocumentEvent& event);
  EventDispatcher<DocumentEvent>::Subscription subscribe(EventDispatcher<DocumentEvent>::Callback callback);

  void blockEvents();
  void unblockEvents();

  void setPositionOfNode(const QString& nodeId, const QPointF& position);
  void setSizeOfNode(const QString& nodeId, const QSizeF& position);

  void addFlowToNode(const QString& nodeId, std::shared_ptr<FlowSaveInfo> flow, bool openFlow);
  void addNodeToFlow(const QString& flowId, std::shared_ptr<INode> node, Config::NodeCreation creation);
  void addTransitionToFlow(const QString& flowId, std::shared_ptr<ITransition> transition);

  void addNodeToPipeline(const QString& flowId, std::shared_ptr<INode> node, Config::NodeCreation creation);
  void addTransitionToPipeline(const QString& flowId, std::shared_ptr<ITransition> transition);

  void addVerificationPropertyToNode(const QString& nodeId, std::shared_ptr<FlowSaveInfo> property, bool openProperty);
  void removeVerificationPropertyFromNode(const QString& flowId, const QString& nodeId);
  std::shared_ptr<FlowSaveInfo> getVerificationPropertyWithId(const QString& flowId) const;
  void addNodeToVerificationProperty(const QString& flowId, std::shared_ptr<INode> node, Config::NodeCreation creation);
  void addTransitionToVerificationProperty(const QString& flowId, std::shared_ptr<ITransition> transition);

  void removeFlowFromNode(const QString& flowId, const QString& nodeId);

  std::shared_ptr<FlowSaveInfo> getPipelineWithId(const QString& pipelineId) const;
  std::shared_ptr<NodeSaveInfo> getPipelineNodeWithId(const QString& nodeId) const;
  std::shared_ptr<FlowSaveInfo> getPipelineWithNode(const QString& nodeId) const;
  std::shared_ptr<TransitionSaveInfo> getPipelineTransitionWithId(const QString& transitionId) const;

  QString name;
  QString version;
  QString rootPath;
  QString saveFile;

private:
  QVector<CanvasSaveInfo> mCanvasInfo;                 /// The canvas save info.
  QVector<std::shared_ptr<INode>> mStructuralNodes;    /// A vector of shared pointers to INode objects representing structural nodes.
  QVector<std::shared_ptr<FlowSaveInfo>> mPipelines;   /// A vector of shared pointers to IFlow objects representing the available pipelines.
  QVector<maki::MissionParameter> mMissionParameters;  /// A vector to the available mission parameters

  std::shared_ptr<EventDispatcher<DocumentEvent>> mScheduler;

  /**
   * @brief Find the family of a construct.
   * @param nodeId The ID of the node.
   * @param nodes The vector of nodes to search.
   * @return QVector<std::shared_ptr<NodeSaveInfo>> A vector of shared pointers to NodeSaveInfo objects representing the family of the construct.
   */
  QVector<std::shared_ptr<NodeSaveInfo>> findFamilyOfFlowNode(const QString& nodeId, const QVector<std::shared_ptr<INode>>& nodes,
                                                              const Types::ControlTypes type) const;

  void findChildrenOfTask(const std::shared_ptr<INode> task, QVector<std::shared_ptr<NodeSaveInfo>>& nodes, const Types::ControlTypes type) const;

  /**
   * @brief Find the parent of a construct.
   * @param nodeId The ID of the node.
   * @param node The node to search.
   * @return std::shared_ptr<NodeSaveInfo> A shared pointer to NodeSaveInfo object representing the parent of the construct.
   */
  std::shared_ptr<NodeSaveInfo> findOwnerTaskOfFlowNode(const QString& nodeId, const std::shared_ptr<INode> node) const;

  /**
   * @brief Get events from a node.
   * @param nodeId The ID of the node.
   * @param nodes The vector of nodes to search.
   * @return QVector<std::shared_ptr<FlowSaveInfo>> A vector of shared pointers to FlowSaveInfo objects representing events.
   */
  QVector<std::shared_ptr<FlowSaveInfo>> getEventsFromNode(const QString& nodeId, QVector<std::shared_ptr<INode>> nodes) const;

  QVector<std::shared_ptr<FlowSaveInfo>> getFlowsFromNode(const QString& nodeId, QVector<std::shared_ptr<INode>> nodes) const;

  /**
   * @brief Get a node by ID.
   * @param nodeId The ID of the node.
   * @param nodes The vector of nodes to search.
   * @return std::shared_ptr<NodeSaveInfo> A shared pointer to NodeSaveInfo object representing the node.
   */
  std::shared_ptr<NodeSaveInfo> getNodeWithId(const QString& nodeId, const QVector<std::shared_ptr<INode>>& nodes) const;

  /**
   * @brief Get a flow by ID.
   * @param flowId The ID of the flow.
   * @param nodes The vector of nodes to search.
   * @return std::shared_ptr<FlowSaveInfo> A shared pointer to FlowSaveInfo object representing the flow.
   */
  std::shared_ptr<FlowSaveInfo> getFlowWithId(const QString& flowId, const QVector<std::shared_ptr<INode>>& nodes) const;

  /**
   * @brief Get a transition by ID.
   * @param transitionId The ID of the transition.
   * @param nodes The vector of nodes to search.
   * @return std::shared_ptr<TransitionSaveInfo> A shared pointer to TransitionSaveInfo object representing the transition.
   */
  std::shared_ptr<TransitionSaveInfo> getTransitionWithId(const QString& transitionId, const QVector<std::shared_ptr<INode>>& nodes) const;
};
