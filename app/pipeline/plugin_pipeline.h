#pragma once

#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include "pipeline.h"  // Pipeline::Info is used for completed-run snapshots.
#include "pipeline_context.h"
#include "pipeline_graph.h"
#include "result.h"

namespace maki
{
class ActionScheduler;
class PipelineActionRegistry;

// UI-facing wrapper around ActionScheduler. Each action owns a separate
// Pipeline runner; process-detail widgets are recreated from live runners or
// immutable completion snapshots whenever the notification is refreshed.
class PluginPipeline : public QObject
{
  Q_OBJECT
public:
  explicit PluginPipeline(QObject* parent = nullptr);
  ~PluginPipeline() override;

  VoidResult run(const PipelineGraph& graph, const PipelineContext& context, bool clearCache);
  bool isRunning() const;
  VoidResult releaseIdleResources();
  VoidResult abort();
  void setMaxParallelActions(int count);
  int maxParallelActions() const;
  PipelineActionRegistry* registry() const;

signals:
  void focusNodeRequested(const QString& nodeId) const;
  void nodeStarted(const QString& nodeId, const QString& displayName);
  void runnerPipelineCreated(const QString& actionId, const QString& nodeId, Pipeline* runner);
  void nodeFinished(const QString& nodeId);
  void nodeFailed(const QString& nodeId, const QString& error);
  void pipelineStarted();
  void pipelineFinished(const QString& generationDir);
  void processOutput(const QString& nodeId, const QByteArray& data, bool stderr);

private:
  ActionScheduler* mScheduler = nullptr;
  QString mProgressId;
  QString mPipelineId;
  QMap<QString, QString> mActiveNodes;
  QHash<QString, QPointer<Pipeline>> mRunners;
  QHash<QString, Pipeline::Info> mCompletedProcessInfo;
  QHash<QString, QString> mNodeNames;
  QHash<QString, QString> mFailedNodes;
  QSet<QString> mSucceededNodes;
  QStringList mNodeOrder;
  int mCompleted = 0;
  int mTotal = 0;
  bool mRefreshQueued = false;
  quint64 mProgressEpoch = 0;

  QWidget* progressWidget() const;
  void refreshProgress(bool error = false);
  void queueProgressRefresh(bool forceUpdate = false);
};

}  // namespace maki
