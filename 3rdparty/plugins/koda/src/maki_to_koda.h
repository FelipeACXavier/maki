
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <any>

#include "ast/ast.h"
#include "ast/error_listener.h"
#include "mission_parameter.h"
#include "plugin/idocument.h"
#include "result.h"
#include "trace/mapping_writer.h"
#include "typing/type_registry.h"

class QJsonArray;

namespace koda
{

enum class TransitionKind
{
  Sequential,
  Error,
  Abort,
  Do,
  Else,
  Signal,
  Unknown
};

struct NodeTransition
{
  const INode* node;
  const ITransition* transition;
};

class MakiToKoda
{
public:
  MakiToKoda(const koda::types::TypeRegistry* registry, std::shared_ptr<maki::trace::MappingWriter> mapper);

  koda::System getAST() const;
  std::vector<koda::Error> getErrors() const;
  Result<QString> generate(const IDocument* document, QVector<const IParameter*> parameters);

private:
  const koda::types::TypeRegistry* mTypeRegistry;
  std::shared_ptr<koda::CollectingErrorListener> mErrorListener;
  std::shared_ptr<maki::trace::MappingWriter> mTraceMapper;
  koda::System mAST;
  QSet<QString> mActiveSubflows;
  QString mCurrentTask;

  void traceNode(const IFlow& flow, const INode& node, const koda::PStrategy& strategy);

  Result<koda::PComponent> buildTask(const INode& task, QVector<const IParameter*> missionParameters);
  Result<koda::PComponent> buildCapability(const INode& capability);

  // Property canvases are expression graphs, independent of behaviour flows.
  struct PropertyGraph
  {
    QHash<QString, const INode*> nodes;
    QHash<QString, QList<std::shared_ptr<ITransition>>> incoming;
    QHash<QString, koda::PPropertyExpr> expressions;
    QSet<QString> active;
  };

  Result<koda::PPropertiesBlock> buildProperties(const INode& task, const std::string& taskName);
  Result<koda::PPropertyStatement> buildPropertyAst(const IFlow& flow, const std::string& taskName);
  Result<koda::PPropertyExpr> buildPropertyExpr(const IFlow& flow, const INode& node, PropertyGraph& graph);
  Result<koda::PPropertyExpr> buildPropertyOperand(const IFlow& flow, const INode& node, const QString& port, PropertyGraph& graph);
  Result<koda::PPropertyObservation> buildPropertyObservation(const IFlow& flow, const INode& node, koda::PropertyExpr::ObservationOp operation);

  Result<koda::PFlow> buildFlowAst(const IFlow& flow);

  std::any buildSequenceFrom(const IFlow& flow, const INode* start, const INode* stop, const INode* scopeOwner = nullptr);

  std::any buildJoinFromFanOut(const IFlow& flow, const INode& splitNode, const QList<NodeTransition>& successors, const INode*& joinNode,
                               const INode* scopeOwner = nullptr);

  std::any buildNodeExpr(const IFlow& flow, const INode& node);
  std::any buildAsyncExpr(const IFlow& flow, const INode& node);
  std::any buildSyncExpr(const IFlow& flow, const INode& node);
  std::any buildStrategyExpr(const IFlow& flow, const INode& node);
  std::any buildFlowAbortExpr(const IFlow& flow, const INode& node);
  std::any buildWithinExpr(const IFlow& flow, const INode& node);
  std::any buildEveryExpr(const IFlow& flow, const INode& node);
  std::any buildRepeatExpr(const IFlow& flow, const INode& node);
  std::any buildRetryExpr(const IFlow& flow, const INode& node);
  std::any buildContinueExpr(const IFlow& flow, const INode& node);
  std::any buildSuccessExpr(const IFlow& flow, const INode& node);
  std::any buildTerminateExpr(const IFlow& flow, const INode& node);
  Result<QList<koda::PStrategyHandler>> buildHandlers(const IFlow& flow, const INode& node);

  Result<koda::PVarDef> buildVarDef(const IParameter* property);
  Result<std::vector<koda::PActionDef>> buildActionDefs(const INode& node, const maki::ListValue& definition);
  Result<koda::PRosDef> buildRosDef(const IFlow& flow);
  koda::PExpr buildExpr(const maki::Value& object);
  std::vector<koda::PExpr> buildArgumentExpr(const maki::ListValue& options);

  QList<NodeTransition> sequentialPredecessorsOf(const INode& node, const IFlow& flow) const;
  QSet<QString> sequentiallyReachableFrom(const INode& node, const IFlow& flow) const;

  int maxSequentialDistanceFromBranches(const IFlow& flow, const QList<NodeTransition>& branches, const INode& target) const;
  int sequentialDistanceBetween(const IFlow& flow, const INode& start, const INode& target) const;

  const INode* findStartNode(const IFlow& flow) const;
  const INode* findDestination(const QString& dstId, const IFlow& flow) const;

  QSet<QString> reachableFrom(const INode& node, const IFlow& flow) const;
  const INode* findNearestCommonJoin(const IFlow& flow, const QList<NodeTransition>& branches, const INode* scopeOwner = nullptr) const;

  bool isEndNode(const INode& node) const;
  bool isStructuralNode(const INode& node) const;

  int maxDistanceFromBranches(const IFlow& flow, const QList<const INode*>& branches, const INode& target) const;

  int distanceBetween(const IFlow& flow, const INode& start, const INode& target) const;

  QList<NodeTransition> successorsOfKind(const INode& node, const IFlow& flow, TransitionKind kind) const;
  QList<NodeTransition> sequentialSuccessorsOf(const INode& node, const IFlow& flow) const;
  QList<NodeTransition> errorSuccessorsOf(const INode& node, const IFlow& flow) const;
  QList<NodeTransition> abortSuccessorsOf(const INode& node, const IFlow& flow) const;
  QList<NodeTransition> doSuccessorsOf(const INode& node, const IFlow& flow) const;
  QList<NodeTransition> elseSuccessorsOf(const INode& node, const IFlow& flow) const;
  QList<NodeTransition> signalSuccessorsOf(const INode& node, const IFlow& flow) const;

  bool isSequentialTransition(const ITransition& transition) const;
  bool isAbortTransition(const ITransition& transition) const;
  bool isErrorTransition(const ITransition& transition) const;
  bool isDoTransition(const ITransition& transition) const;
  bool isElseTransition(const ITransition& transition) const;
  bool isSignalTransition(const ITransition& transition) const;

  TransitionKind transitionKind(const ITransition& transition) const;

  std::string format(QString input, const QString& token = "") const;

  Result<koda::PExpr> buildValueExpr(const koda::types::TypeReference& type, const maki::Value* value);
  QList<NodeTransition> subFlowEntrySuccessorsOf(const INode& owner, const IFlow& flow, const QString& subFlowId) const;
  std::any buildSubFlow(const IFlow& flow, const INode& owner, const QString& subFlowId);

  void indexNodeTree(const INode& node, QHash<QString, const INode*>& nodes) const;
  QHash<QString, const INode*> indexFlowNodes(const IFlow& flow) const;
  void collectDescendantIds(const INode& owner, QSet<QString>& ids) const;
  QSet<QString> subtreeIds(const INode& owner) const;
  static bool isNoOpStrategy(const PStrategy& strategy);
};

}  // namespace koda
