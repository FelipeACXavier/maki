#include "action_scheduler.h"

#include <QQueue>
#include <QScopedValueRollback>
#include <QTimer>
#include <algorithm>

#include "logging.h"
#include "pipeline.h"
#include "pipeline_action.h"
#include "plugin_action_registry.h"

namespace maki
{

namespace
{
// An unqualified action ID cannot establish plugin-directory ownership;
// conservatively treat it as sharing the entire build root.
QString writeScope(const QString& actionId)
{
  const auto separator = actionId.indexOf('.');
  return separator > 0 ? actionId.left(separator) : QStringLiteral("*");
}
}  // namespace

ActionScheduler::ActionScheduler(PipelineActionRegistry* registry, QObject* parent)
    : QObject(parent)
    , mRegistry(registry)
{
}

ActionScheduler::~ActionScheduler()
{
  // QProcesses must not be left running when their owning scheduler is deleted.
  for (auto it = mNodes.begin(); it != mNodes.end(); ++it)
    if (it->runner)
    {
      it->runner->blockSignals(true);
      it->runner->abort(true);
    }
}

void ActionScheduler::setMaxParallelActions(int count)
{
  mMaxParallel = std::max(1, count);
  if (mRunning)
    schedulePump();
}

int ActionScheduler::maxParallelActions() const
{
  return mMaxParallel;
}

bool ActionScheduler::isRunning() const
{
  return mRunning;
}

VoidResult ActionScheduler::releaseIdleResources()
{
  if (mRunning || mPumping || mFinishing)
    return VoidResult::Failed("Pipeline is still executing");

  // Completed runners may still be waiting for deleteLater. Destroy them
  // synchronously while the plugin libraries (and callbacks) are alive.
  for (auto* runner : findChildren<Pipeline*>(QString(), Qt::FindDirectChildrenOnly))
    if (runner->isRunning())
      return VoidResult::Failed("A pipeline runner is still running");

  ++mEpoch;
  for (auto* runner : findChildren<Pipeline*>(QString(), Qt::FindDirectChildrenOnly))
    delete runner;

  mNodes.clear();
  mOrder.clear();
  mContext = PipelineContext{};
  return VoidResult();
}

const PipelineContext& ActionScheduler::context() const
{
  return mContext;
}

VoidResult ActionScheduler::prepare(const PipelineGraph& graph)
{
  if (!mRegistry)
    return VoidResult::Failed("Pipeline action registry is null");

  mNodes.clear();
  mOrder.clear();

  QHash<QString, int> indegree;
  QHash<QString, QStringList> successors;

  for (const auto& definition : graph.nodes)
  {
    if (definition.id.isEmpty() || mNodes.contains(definition.id))
      return VoidResult::Failed("Empty or duplicate pipeline node ID: '{}'", definition.id);

    auto action = mRegistry->action(definition.actionId);
    if (!action)
      return VoidResult::Failed("Pipeline action '{}' is not registered", definition.actionId);

    NodeRun node;
    node.definition = definition;
    node.writeScope = writeScope(action->id());
    node.action = std::move(action);
    mNodes.insert(definition.id, std::move(node));
    mOrder.append(definition.id);
    indegree.insert(definition.id, 0);
  }

  for (const auto& edge : graph.edges)
  {
    if (!mNodes.contains(edge.from) || !mNodes.contains(edge.to))
      return VoidResult::Failed("Unknown pipeline edge: '{}' -> '{}'", edge.from, edge.to);

    if (!mNodes[edge.to].predecessors.contains(edge.from))
    {
      mNodes[edge.to].predecessors.insert(edge.from);
      ++indegree[edge.to];
      successors[edge.from].append(edge.to);
    }
  }

  // Validate explicit edges; type-based cycles are diagnosed if scheduling
  // later becomes blocked. Do not require actions to produce their declared
  // types: some current MAKI actions deliberately produce no artifacts.
  QQueue<QString> queue;
  for (const auto& id : mOrder)
    if (indegree.value(id) == 0)
      queue.enqueue(id);

  int visited = 0;
  while (!queue.isEmpty())
  {
    const QString id = queue.dequeue();
    ++visited;
    for (const auto& successor : successors.value(id))
      if (--indegree[successor] == 0)
        queue.enqueue(successor);
  }

  if (visited != mNodes.size())
    return VoidResult::Failed("Pipeline graph contains a cycle");

  return VoidResult();
}

VoidResult ActionScheduler::run(const PipelineGraph& graph, const PipelineContext& context)
{
  if (mRunning || mPumping || mFinishing)
    return VoidResult::Failed("A plugin pipeline is already running");

  // Never reuse an earlier run's queued callbacks.
  ++mEpoch;
  mContext = context;
  mFirstError.clear();
  mActive = 0;
  mStopping = false;
  mAborted = false;
  mPumping = false;

  auto prepared = prepare(graph);
  if (!prepared)
  {
    mNodes.clear();
    mOrder.clear();
    return prepared;
  }

  mRunning = true;
  emit started();
  schedulePump();

  return VoidResult();
}

bool ActionScheduler::ready(const NodeRun& node) const
{
  if (node.status != Status::Pending)
    return false;

  // Explicit graph edges are ordering requirements regardless of types.
  for (const auto& predecessor : node.predecessors)
    if (mNodes.value(predecessor).status != Status::Succeeded)
      return false;

  // Every consumed type must be present in committed context artifacts.
  for (const auto& type : node.action->consumes())
    if (!mContext.hasType(type))
      return false;

  // Existing plugins write under context.buildDir / plugin_name.
  // Do not overlap actions from the same plugin until write locations are
  // explicitly declared by the SDK. '*' locks the shared build root.
  for (auto it = mNodes.cbegin(); it != mNodes.cend(); ++it)
    if (it->status == Status::Running && (it->writeScope == node.writeScope || it->writeScope == "*" || node.writeScope == "*"))
      return false;

  return true;
}

void ActionScheduler::schedulePump()
{
  const auto epoch = mEpoch;
  QTimer::singleShot(0, this, [this, epoch] {
    if (epoch == mEpoch && mRunning)
      pump();
  });
}

void ActionScheduler::pump()
{
  if (mPumping || !mRunning)
    return;

  mPumping = true;
  while (!mStopping && mActive < mMaxParallel)
  {
    QString candidate;
    for (const auto& id : mOrder)
      if (ready(mNodes.value(id)))
      {
        candidate = id;
        break;
      }

    if (candidate.isEmpty())
      break;

    startNode(candidate);
  }
  mPumping = false;
  maybeFinish();
}

void ActionScheduler::startNode(const QString& id)
{
  auto& node = mNodes[id];
  node.status = Status::Running;
  ++mActive;
  const auto epoch = mEpoch;

  // No shared QProcess queue or global pending-artifact list.
  auto* runner = new Pipeline(this);
  runner->setName(id);
  node.runner = runner;

  connect(runner, &Pipeline::readyReadStandardOutput, this, [this, id, epoch](const QByteArray& data) {
    if (epoch == mEpoch)
      emit processOutput(id, data, false);
  });
  connect(runner, &Pipeline::readyReadStandardError, this, [this, id, epoch](const QByteArray& data) {
    if (epoch == mEpoch)
      emit processOutput(id, data, true);
  });
  connect(runner, &Pipeline::finishedLast, this, [this, id, epoch](const Pipeline::Info&, int exitCode, const QString& message) {
    if (epoch != mEpoch || !mNodes.contains(id))
      return;
    if (mNodes[id].status == Status::Stopping)
      settleFailure(id, mNodes[id].failureReason, epoch);
    else if (exitCode == 0 && !mStopping)
      succeed(id, epoch);
    else
      fail(id, message.isEmpty() ? "Process aborted or failed" : message, epoch);
  });
  connect(runner, &Pipeline::errorOccurred, this, [this, id, epoch](const Pipeline::Info&, QProcess::ProcessError, const QString& message) {
    // Pipeline owns process termination and emits finishedLast once. We do not
    // release the action slot on a non-terminal QProcess error.
    if (epoch == mEpoch)
      LOG_WARNING("Action '{}' process error: {}", id, message);
  });

  // Notify observers only after the runner is registered. Observers may
  // synchronously cancel the pipeline from these signals.
  emit runnerPipelineCreated(node.action->id(), id, runner);
  emit nodeStarted(id, node.definition.displayName.isEmpty() ? node.action->displayName() : node.definition.displayName);
  if (!mRunning || mStopping || node.status != Status::Running)
    return;

  auto args = node.action->defaultParameters();
  for (const auto& [key, value] : node.definition.parameters)
    if (value.isValid() || !args.contains(key))
      args.insert_or_assign(key, value);

  // run() is synchronous on the UI thread, but the external processes run
  // asynchronously. The snapshot prevents actions from seeing half-commits.
  const PipelineContext snapshot = mContext;
  const auto result = node.action->run(snapshot, args, runner);
  if (!result)
  {
    fail(id, QString::fromStdString(result.ErrorMessage()), epoch);
    return;
  }

  node.pendingArtifacts = result.Value();
  if (runner->size() == 0)
  {
    succeed(id, epoch);
    return;
  }

  const auto started = runner->start();
  if (!started)
    fail(id, QString::fromStdString(started.ErrorMessage()), epoch);
}

void ActionScheduler::succeed(const QString& id, quint64 epoch)
{
  if (epoch != mEpoch || !mNodes.contains(id) || mNodes[id].status != Status::Running)
    return;

  auto& node = mNodes[id];

  // Optional strict validation intentionally DISABLED:
  // for (const auto& artifact : node.pendingArtifacts)
  //   if (!node.action->produces().contains(artifact.type))
  //     return fail(id, "Undeclared artifact type: " + artifact.type, epoch);

  // PipelineContext::addArtifact uses QMap::insert: later commits overwrite
  // earlier artifacts with the same ID, as requested.
  for (const auto& artifact : node.pendingArtifacts)
    mContext.addArtifact(artifact);

  node.pendingArtifacts.clear();
  node.status = Status::Succeeded;
  --mActive;
  if (node.runner)
    node.runner->deleteLater();
  node.runner = nullptr;

  emit nodeFinished(id);
  schedulePump();
}

void ActionScheduler::stopOtherRunners(const QString& excludedId)
{
  const auto epoch = mEpoch;
  for (const auto& id : mOrder)
  {
    if (id == excludedId || mNodes[id].status != Status::Running)
      continue;

    if (auto* runner = mNodes[id].runner.data())
      if (runner->isRunning())
        runner->abort(false);  // The runner emits finishedLast on completion.
      else
        fail(id, "Cancelled", epoch);
    else
      fail(id, "Cancelled", epoch);
  }
}

void ActionScheduler::settleFailure(const QString& id, const QString& error, quint64 epoch)
{
  if (epoch != mEpoch || !mNodes.contains(id))
    return;

  auto& node = mNodes[id];
  if (node.status != Status::Running && node.status != Status::Stopping)
    return;

  const bool firstFailure = !mStopping;
  mStopping = true;
  node.status = Status::Failed;
  node.pendingArtifacts.clear();
  --mActive;

  if (auto* runner = node.runner.data())
    runner->deleteLater();  // All its processes have reached a terminal state.
  node.runner = nullptr;

  if (mFirstError.isEmpty())
    mFirstError = QString("Action '%1' failed: %2").arg(node.action->displayName(), error);

  emit nodeFailed(id, error);
  if (firstFailure)
    stopOtherRunners(id);

  schedulePump();
}

void ActionScheduler::fail(const QString& id, const QString& error, quint64 epoch)
{
  if (epoch != mEpoch || !mNodes.contains(id) || mNodes[id].status != Status::Running)
    return;

  auto& node = mNodes[id];
  if (auto* runner = node.runner.data(); runner && runner->isRunning())
  {
    // Do NOT release the slot until the process actually terminates. Otherwise
    // a pipeline can report completion while child processes are still alive.
    const bool firstFailure = !mStopping;
    mStopping = true;
    if (mFirstError.isEmpty())
      mFirstError = QString("Action '%1' failed: %2").arg(node.action->displayName(), error);

    node.status = Status::Stopping;
    node.failureReason = error;
    node.pendingArtifacts.clear();
    if (firstFailure)
      stopOtherRunners(id);

    runner->abort(false);
    return;
  }

  settleFailure(id, error, epoch);
}

QString ActionScheduler::blockedReason() const
{
  QStringList blocked;
  for (const auto& id : mOrder)
  {
    const auto& node = mNodes[id];
    if (node.status != Status::Pending)
      continue;

    QStringList missing;
    for (const auto& type : node.action->consumes())
      if (!mContext.hasType(type))
        missing.append(type);

    QStringList parents;
    for (const auto& predecessor : node.predecessors)
      if (mNodes.value(predecessor).status != Status::Succeeded)
        parents.append(predecessor);

    blocked.append(QString("%1 [missing artifacts: %2; predecessors: %3]").arg(node.action->displayName(), missing.join(", "), parents.join(", ")));
  }
  return QString("Pipeline blocked by unsatisfied dependencies: ") + blocked.join(" | ");
}

void ActionScheduler::maybeFinish()
{
  if (!mRunning || mActive != 0)
    return;

  if (!mStopping)
  {
    for (const auto& id : mOrder)
      if (mNodes.value(id).status != Status::Succeeded)
      {
        mFirstError = blockedReason();
        mStopping = true;
        break;
      }
  }

  const bool success = !mStopping;
  const QString message = success ? mContext.projectDir.absolutePath() : (mAborted ? QStringLiteral("Pipeline aborted") : mFirstError);
  mRunning = false;
  QScopedValueRollback<bool> finishing(mFinishing, true);
  emit finished(success, message);
}

VoidResult ActionScheduler::abort()
{
  if (!mRunning)
    return VoidResult();

  mAborted = true;
  mStopping = true;
  if (mFirstError.isEmpty())
    mFirstError = "Pipeline aborted";

  stopOtherRunners();
  // Important: even when no subprocess exists, the pipeline terminates once.
  schedulePump();
  return VoidResult();
}

}  // namespace maki
