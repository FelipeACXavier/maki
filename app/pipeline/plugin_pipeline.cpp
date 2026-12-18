#include "plugin_pipeline.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QSvgWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>
#include <oclero/qlementine.hpp>
#include <oclero/qlementine/widgets/Label.hpp>

#include "action_scheduler.h"
#include "app_configs.h"
#include "notifications.h"
#include "plugin_action_registry.h"
#include "style_helpers.h"
#include "widgets/clickable_label.h"
#include "widgets/progress_bar.h"

namespace maki
{
static const QString ERROR_ICON = ":/icons/reject.svg";
static const QString SUCCESS_ICON = ":/icons/accept.svg";
static const QString RUNNING_ICON = ":/icons/running.svg";

PluginPipeline::PluginPipeline(QObject* parent)
    : QObject(parent)
    , mScheduler(new ActionScheduler(&PipelineActionRegistry::instance(), this))
{
  connect(mScheduler, &ActionScheduler::started, this, &PluginPipeline::pipelineStarted);

  // Note: your local code has renamed the original runnerCreated signal to
  // runnerPipelineCreated. If the scheduler still uses runnerCreated, change
  // only the sender signal identifier on the next line.
  connect(mScheduler, &ActionScheduler::runnerPipelineCreated, this, [this](const QString& actionId, const QString& nodeId, Pipeline* runner) {
    if (!runner)
      return;

    mRunners.insert(nodeId, runner);

    // Refresh on process transitions, NOT on every stdout/stderr chunk.
    // The per-process 'finished' signal fires before Pipeline advances its
    // internal status, so use a queued refresh rather than rendering inline.
    connect(runner, &Pipeline::startingProcess, this, [this](const Pipeline::Info&, const QString&, const QStringList&) { queueProgressRefresh(); });
    connect(runner, &Pipeline::processStarted, this, [this](const Pipeline::Info&, const QString&, const QStringList&) { queueProgressRefresh(); });
    connect(runner, &Pipeline::finished, this, [this](const Pipeline::Info&, int, QProcess::ExitStatus) { queueProgressRefresh(); });
    connect(runner, &Pipeline::finishedGroup, this, [this](const Pipeline::Info&, const QString&, int, const QString&) { queueProgressRefresh(); });

    // Pipeline::finishedLast receives an Info snapshot constructed before
    // its groups are cleared. Keep it because the scheduler deletes runners.
    connect(runner, &Pipeline::finishedLast, this, [this, nodeId](const Pipeline::Info& info, int, const QString&) {
      mRunners[nodeId] = nullptr;
      auto snapshot = info;
      auto detach = [](QString& text) { text = QString(text.constData(), text.size()); };
      detach(snapshot.current);
      detach(snapshot.currentPath);
      for (auto& group : snapshot.groupInfo)
      {
        detach(group.name);
        for (auto& process : group.processes)
        {
          detach(process.name);
          detach(process.originalName);
        }
      }
      mCompletedProcessInfo.insert(nodeId, std::move(snapshot));
      queueProgressRefresh(true);
    });

    emit runnerPipelineCreated(actionId, nodeId, runner);
    queueProgressRefresh();
  });
  connect(mScheduler, &ActionScheduler::nodeStarted, this, [this](const QString& id, const QString& displayName) {
    const QString label(displayName.constData(), displayName.size());
    mActiveNodes.insert(id, label);
    mNodeNames.insert(id, label);
    emit nodeStarted(id, label);
    refreshProgress();
  });
  connect(mScheduler, &ActionScheduler::nodeFinished, this, [this](const QString& id) {
    mActiveNodes.remove(id);
    mSucceededNodes.insert(id);
    ++mCompleted;
    emit nodeFinished(id);
    refreshProgress(false);
  });
  connect(mScheduler, &ActionScheduler::nodeFailed, this, [this](const QString& id, const QString& error) {
    mActiveNodes.remove(id);
    mFailedNodes.insert(id, error);
    emit nodeFailed(id, error);
    refreshProgress(true);
  });
  connect(mScheduler, &ActionScheduler::processOutput, this, &PluginPipeline::processOutput);
  connect(mScheduler, &ActionScheduler::finished, this, [this](bool success, const QString& message) {
    if (success)
    {
      refreshProgress();
      emit pipelineFinished(message);
    }
    else
    {
      refreshProgress(true);
      NOTIFY_ERROR("Pipeline Progress", "{}", message);
      emit pipelineFinished(QString());
    }
  });
}

PluginPipeline::~PluginPipeline() = default;

PipelineActionRegistry* PluginPipeline::registry() const
{
  return &PipelineActionRegistry::instance();
}

bool PluginPipeline::isRunning() const
{
  return mScheduler->isRunning();
}

VoidResult PluginPipeline::releaseIdleResources()
{
  RETURN_ON_FAILURE(mScheduler->releaseIdleResources());
  mActiveNodes.clear();
  mRunners.clear();
  mCompletedProcessInfo.clear();
  mNodeNames.clear();
  mFailedNodes.clear();
  mSucceededNodes.clear();
  mNodeOrder.clear();
  mPipelineId.clear();
  mCompleted = 0;
  mTotal = 0;
  mRefreshQueued = false;
  ++mProgressEpoch;
  return VoidResult();
}

void PluginPipeline::setMaxParallelActions(int count)
{
  mScheduler->setMaxParallelActions(count);
}

int PluginPipeline::maxParallelActions() const
{
  return mScheduler->maxParallelActions();
}

VoidResult PluginPipeline::abort()
{
  return mScheduler->abort();
}

VoidResult PluginPipeline::run(const PipelineGraph& graph, const PipelineContext& context, bool clearCache)
{
  if (isRunning())
    return VoidResult::Failed("A plugin pipeline is already running");

  PipelineContext executionContext = context;
  if (!clearCache)
  {
    const auto previous = mScheduler->context().artifacts();
    for (auto it = previous.cbegin(); it != previous.cend(); ++it)
      executionContext.addArtifact(it.value());
    const auto incoming = context.artifacts();
    for (auto it = incoming.cbegin(); it != incoming.cend(); ++it)
      executionContext.addArtifact(it.value());
  }

  mActiveNodes.clear();
  mRunners.clear();
  mCompletedProcessInfo.clear();
  mNodeNames.clear();
  mFailedNodes.clear();
  mSucceededNodes.clear();
  mNodeOrder.clear();
  for (const auto& node : graph.nodes)
  {
    mNodeOrder.push_back(node.id);
    mNodeNames.insert(node.id, node.displayName.isEmpty() ? node.actionId : node.displayName);
  }

  mCompleted = 0;
  mTotal = graph.nodes.size();
  mProgressId.clear();
  mPipelineId = graph.id;
  mRefreshQueued = false;
  ++mProgressEpoch;

  return mScheduler->run(graph, executionContext);
}

void PluginPipeline::queueProgressRefresh(bool forceUpdate)
{
  if (mRefreshQueued)
    return;

  mRefreshQueued = true;
  const auto epoch = mProgressEpoch;
  QTimer::singleShot(0, this, [this, forceUpdate, epoch]() {
    if (epoch != mProgressEpoch)
      return;
    mRefreshQueued = false;
    if (mScheduler->isRunning() || forceUpdate)
      refreshProgress();
  });
}

void PluginPipeline::refreshProgress(bool error)
{
  if (error)
    mProgressId = NOTIFY_LONG_ERROR(mProgressId, "Pipeline Progress", progressWidget());
  else
    mProgressId = NOTIFY_LONG_INFO(mProgressId, "Pipeline Progress", progressWidget());
}

QWidget* PluginPipeline::progressWidget() const
{
  auto* style = oclero::qlementine::appStyle();
  const auto theme = style->theme();

  auto* container = new QWidget();
  container->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  auto* layout = new QVBoxLayout(container);
  layout->setContentsMargins(theme.spacing, theme.spacing, theme.spacing, theme.spacing);
  layout->setSpacing(theme.spacing);

  auto* headerRow = new QWidget(container);
  headerRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

  auto* headerLayout = new QHBoxLayout(headerRow);
  headerLayout->setContentsMargins(0, 2, 0, 2);
  headerLayout->setSpacing(theme.spacing);

  auto* summary = new QLabel(QString("%1 / %2 actions").arg(mCompleted).arg(mTotal), container);

  auto* progress = new maki::ProgressBar(container);
  progress->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  progress->setRange(0, mTotal > 0 ? mTotal : 1);
  progress->setValue(mCompleted);
  progress->setTextVisible(false);

  headerLayout->addWidget(progress);
  headerLayout->addWidget(summary);
  layout->addWidget(headerRow);

  auto* divider = new QFrame(container);
  divider->setFrameShape(QFrame::HLine);
  layout->addWidget(divider);

  QStringList availableNodes;
  for (const auto& key : mRunners.keys())
    availableNodes << key;

  // Stable graph order makes the notification easier to read when parallel
  // actions finish in nondeterministic order.
  int nodeIndex = 1;
  for (const auto& id : mNodeOrder)
  {
    const bool running = mActiveNodes.contains(id);
    const bool succeeded = mSucceededNodes.contains(id);
    const bool failed = mFailedNodes.contains(id);
    if (!running && !succeeded && !failed)
      continue;  // Don't clutter the notification with pending actions.

    auto* panel = new QFrame(container);
    panel->setFrameShape(QFrame::StyledPanel);

    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(theme.spacing, 0, theme.spacing, 0);
    const auto iconPadding = theme.spacing / 2;
    panelLayout->setSpacing(theme.spacing / 2);

    const auto iconPath = QString(failed ? ERROR_ICON : succeeded ? SUCCESS_ICON : RUNNING_ICON);
    const auto iconColor = failed ? theme.statusColorError : succeeded ? theme.statusColorSuccess : theme.primaryColorForeground;
    auto* icon = new QSvgWidget(container);
    icon->setFixedSize(Config::SMALL_BUTTON_SIZE - QSize{iconPadding, iconPadding});
    icon->load(colorSvg(iconPath, iconColor.name()));

    auto* heading = new maki::ClickableLabel(panel);
    heading->setText(QString("%1 - %2").arg(nodeIndex++).arg(mNodeNames.value(id, id)));
    heading->setToolTip(tr("Navigate to pipeline action"));
    heading->setRole(oclero::qlementine::TextRole::H5);
    connect(heading, &maki::ClickableLabel::clicked, this, [this, id]() { emit focusNodeRequested(id); });

    auto* actionRow = new QWidget(panel);
    actionRow->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto* rowLayout = new QHBoxLayout(actionRow);
    rowLayout->setContentsMargins(0, 2, 0, 2);
    rowLayout->setSpacing(theme.spacing);

    rowLayout->addWidget(heading);
    rowLayout->addWidget(icon);
    panelLayout->addWidget(actionRow);

    const auto completed = mCompletedProcessInfo.constFind(id);
    if (completed != mCompletedProcessInfo.cend())
    {
      // Completed action: reconstruct its detailed progress from the snapshot.
      panelLayout->addWidget(Pipeline::progressWidgetFromInfo(completed.value(), true));
    }
    else if (auto* runner = mRunners.value(id).data())
    {
      // Running action: use its current progress information.
      panelLayout->addWidget(runner->progressWidget(true));
    }

    layout->addWidget(panel);
  }

  return container;
}

}  // namespace maki
