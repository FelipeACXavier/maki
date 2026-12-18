#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <memory>

#include "pipeline.h"
#include "pipeline_artifact.h"
#include "pipeline_context.h"
#include "pipeline_graph.h"
#include "result.h"

namespace maki
{
class PipelineActionRegistry;
class IPipelineAction;

/**
 * Dependency-aware executor for MAKI pipeline nodes.
 *
 * All scheduling and IPipelineAction::run() calls happen on the owning Qt
 * thread. Each running action gets its own Pipeline and hence its own process
 * queue; the QProcesses execute concurrently, up to maxParallelActions.
 *
 * Artifact commits happen only after a node's process queue completes.
 * Build-directory safety is conservatively approximated by serializing actions
 * with the same plugin namespace (the part of action->id() before '.').
 */
class ActionScheduler final : public QObject
{
  Q_OBJECT
public:
  explicit ActionScheduler(PipelineActionRegistry* registry, QObject* parent = nullptr);
  ~ActionScheduler() override;

  VoidResult run(const PipelineGraph& graph, const PipelineContext& context);
  VoidResult abort();
  bool isRunning() const;
  VoidResult releaseIdleResources();
  void setMaxParallelActions(int count);
  int maxParallelActions() const;
  const PipelineContext& context() const;

signals:
  void started();
  void nodeStarted(const QString& nodeId, const QString& displayName);
  void runnerPipelineCreated(const QString& actionId, const QString& nodeId, Pipeline* runner);
  void nodeFinished(const QString& nodeId);
  void nodeFailed(const QString& nodeId, const QString& error);
  void processOutput(const QString& nodeId, const QByteArray& data, bool stderr);
  void finished(bool success, const QString& message);

private:
  enum class Status
  {
    Pending,
    Running,
    Stopping,
    Succeeded,
    Failed
  };

  struct NodeRun
  {
    PipelineNode definition;
    std::shared_ptr<IPipelineAction> action;
    QSet<QString> predecessors;
    QString writeScope;
    Status status = Status::Pending;
    QPointer<Pipeline> runner;
    Artifacts pendingArtifacts;
    QString failureReason;
  };

  PipelineActionRegistry* mRegistry = nullptr;  // Non-owning
  PipelineContext mContext;
  QHash<QString, NodeRun> mNodes;
  QStringList mOrder;
  QString mFirstError;
  int mActive = 0;
  int mMaxParallel = 4;
  bool mRunning = false;
  bool mStopping = false;
  bool mAborted = false;
  bool mPumping = false;
  bool mFinishing = false;
  quint64 mEpoch = 0;

  VoidResult prepare(const PipelineGraph& graph);
  bool ready(const NodeRun& node) const;
  void schedulePump();
  void pump();
  void startNode(const QString& id);
  void succeed(const QString& id, quint64 epoch);
  void fail(const QString& id, const QString& error, quint64 epoch);
  void stopOtherRunners(const QString& excludedId = {});
  void settleFailure(const QString& id, const QString& error, quint64 epoch);
  void maybeFinish();
  QString blockedReason() const;
};
}  // namespace maki
