#include "pipeline.h"

#include <QFileInfo>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <oclero/qlementine/widgets/Label.hpp>

#ifdef Q_OS_UNIX
#include <signal.h>
#include <sys/types.h>
#endif

#include "ipipeline.h"
#include "logging.h"
#include "macros.h"
#include "result.h"
#include "widgets/progress_bar.h"

static const QString DEFAULT_GROUP = "Default";
static const int SUCCESS = 0;
static const bool SYNC_ABORT = true;
static const QRegularExpression ansiRe("\x1B\\[[0-9;?]*[ -/]*[@-~]", QRegularExpression::DontCaptureOption);

Pipeline::Pipeline(QObject* parent)
    : QObject(parent)
    , mState(State::Idle)
    , mName("")
    , mRunningProcess(nullptr)
    , mGroupIndex(0)
    , mCurrentGroup("")
{
  // Pipeline always has at least one, default, group
  auto group = std::make_shared<PipelineGroup>();
  group->name = DEFAULT_GROUP;
  group->processes = {};
  mGroups.push_back(group);
}

Pipeline::~Pipeline()
{
  blockSignals(true);
  abort(SYNC_ABORT);
}

QString Pipeline::name() const
{
  return mName;
}

void Pipeline::setName(const QString& name)
{
  mName = name;
}

int Pipeline::size() const
{
  return maki::accumulate<int>(mGroups, [](int total, const auto& opt) { return total + opt->size(); });
}

bool Pipeline::isRunning() const
{
  std::unique_lock<std::mutex> lock(mStateMutex);
  return mState != State::Idle;
}

VoidResult Pipeline::abort(bool syncAbort)
{
  {
    std::unique_lock<std::mutex> lock(mStateMutex);

    if (mState == State::Aborting && !syncAbort)
      return VoidResult();

    if (mState == State::Idle)
      return VoidResult();

    mState = State::Aborting;
  }

  if (!mRunningProcess || !mRunningProcess->process)
  {
    finishAbort();
    return VoidResult();
  }

  QPointer<QProcess> process = mRunningProcess->process;

  if (process->state() == QProcess::NotRunning)
  {
    finishAbort();
    return VoidResult();
  }

  // Retrieve the process-specific shutdown configuration.
  const int timeout = process->property("abortTimeoutMs").isValid() ? process->property("abortTimeoutMs").toInt() : 2500;
  const auto signal = process->property("abortSignal");

// TODO: Make this an option when registering the process
// Request graceful termination.
#ifdef Q_OS_UNIX
  if (signal.isValid() && process->processId() > 0)
  {
    const auto pid = process->processId();
    const int result = ::kill(static_cast<pid_t>(pid), SIGINT);

    LOG_DEBUG("Sending SIGINT to PID {}: result {}", pid, result);
    if (result != 0)
    {
      LOG_DEBUG("SIGINT to PID {} failed: {}, terminating", pid, result);
      process->terminate();
    }
  }
  else
#endif
  {
    LOG_INFO("Terminating process");
    process->terminate();
  }

  if (syncAbort)
  {
    if (process && process->state() != QProcess::NotRunning && !process->waitForFinished(timeout))
    {
      if (process && process->state() != QProcess::NotRunning)
      {
        process->kill();

        if (process && !process->waitForFinished(2500))
          return VoidResult::Failed("Failed to stop process after SIGKILL");
      }
    }

    finishAbort();
  }
  else
  {
    QTimer::singleShot(timeout, this, [process]() {
      LOG_INFO("Timeout, trying to kill process");
      if (process && process->state() != QProcess::NotRunning)
      {
        LOG_INFO("Timeout, killing process");
        process->kill();
      }
    });
  }

  return VoidResult();
}

void Pipeline::finishAbort()
{
  {
    std::unique_lock<std::mutex> lock(mStateMutex);
    if (mState != State::Aborting)
      return;  // Idempotent: finishedLast is emitted exactly once.
    mState = State::Idle;
  }

  const Info info = constructInfo();
  mRunningProcess.reset();
  clearGroups();
  emit finishedLast(info, 130, "Aborted");
}

int Pipeline::getIndexOfGroup(const QString& name) const
{
  for (uint32_t i = 0; i < mGroups.size(); ++i)
    if (mGroups.at(i)->name == name)
      return (int)i;

  return -1;
}

std::shared_ptr<Pipeline::PipelineGroup> Pipeline::getGroup()
{
  if (mGroupIndex >= mGroups.size())
    return nullptr;

  return mGroups.at(mGroupIndex);
}

int Pipeline::getIndexofFirstNonEmptyGroup() const
{
  for (uint32_t i = mGroupIndex; i < mGroups.size(); ++i)
  {
    const auto group = mGroups.at(i);
    if (!group->isEmpty())
      return (int)i;
  }

  return -1;
}

void Pipeline::clearGroups()
{
  for (auto it = mGroups.begin(); it != mGroups.end();)
  {
    for (const auto& entry : (*it)->processes)
    {
      if (auto* process = entry->process)
      {
        process->disconnect(this);
        if (process->parent() == this)
          process->deleteLater();
        entry->process = nullptr;
      }
    }

    if ((*it)->name == DEFAULT_GROUP)
    {
      (*it)->processes.clear();
      ++it;
    }
    else
    {
      it = mGroups.erase(it);
    }
  }

  mRunningProcess.reset();
  mGroupIndex = 0;
  mCurrentGroup.clear();
}

void Pipeline::startGroup(const QString& groupName)
{
  int index = getIndexOfGroup(groupName);
  if (index >= 0)
  {
    mGroupIndex = index;
    return;
  }

  auto group = std::make_shared<PipelineGroup>();
  group->name = groupName;
  group->processes = {};

  mGroupIndex = mGroups.size();
  mGroups.push_back(group);
}

void Pipeline::endGroup()
{
  // Reset to the default group index
  mGroupIndex = 0;
}

VoidResult Pipeline::add(QProcess* process, maki::OnFail onFail, std::function<void(int& exitCode, QProcess::ExitStatus& status)> callback,
                         const QStringList& filters)
{
  if (!process)
    return VoidResult::Failed("Null QProcess");

  QString exe = QStandardPaths::findExecutable(process->program());
  if (exe.isEmpty() && !QFileInfo(process->program()).isExecutable())
    return VoidResult::Failed("Executable not found in PATH: {}", process->program());

  auto group = getGroup();
  if (!group)
    return VoidResult::Failed("Invalid group");

  // Own unparented processes; a plugin may still explicitly own its process.
  if (!process->parent())
    process->setParent(this);

  connect(process, &QProcess::finished, this, &Pipeline::onFinished);
  connect(process, &QProcess::readyReadStandardOutput, this, &Pipeline::onReadyReadStandardOutput);
  connect(process, &QProcess::readyReadStandardError, this, &Pipeline::onReadyReadStandardError);
  connect(process, &QProcess::errorOccurred, this, &Pipeline::onErrorOccurred);

  auto pp = std::make_shared<PipelineProcess>();
  pp->command = process->program();
  pp->arguments = process->arguments();
  pp->process = process;
  pp->onFail = onFail;
  pp->onFinish = callback;
  pp->state = State::Idle;
  pp->filters = filters;
  group->processes.push_back(pp);

  LOG_DEBUG("Adding process to group: {} ({})", group->name, group->size());
  return VoidResult();
}

VoidResult Pipeline::start()
{
  if (isRunning())
    return VoidResult::Failed("Pipeline is already running");

  mGroupIndex = 0;
  mCurrentGroup.clear();
  return start(DEFAULT_GROUP, true);
}

VoidResult Pipeline::start(const QString& groupName, bool first)
{
  {
    std::unique_lock<std::mutex> lock(mStateMutex);
    if (mState == State::Aborting)
      return VoidResult::Failed("Pipeline is aborting");
  }

  int index = getIndexOfGroup(groupName);
  if (index < 0)
    return VoidResult::Failed("No group with name: {}", groupName);

  auto group = mGroups.at(index);
  if (group->isEmpty())
  {
    index = getIndexofFirstNonEmptyGroup();
    if (index < 0)
      return VoidResult();

    group = mGroups.at(index);
  }
  mGroupIndex = index;

  const int processIndex = group->getNextIndex();
  if (processIndex < 0)
    return VoidResult::Failed("No pending process to start");

  mRunningProcess = group->processes.at(processIndex);
  if (mRunningProcess->state != State::Idle || !mRunningProcess->process)
    return VoidResult::Failed("Cannot start a non-idle process");

  auto* process = mRunningProcess->process;
  const QString programName = process->program();
  const QStringList args = process->arguments();
  mRunningProcess->state = State::Running;
  {
    // Set Running BEFORE QProcess::start(): FailedToStart may emit immediately.
    std::unique_lock<std::mutex> lock(mStateMutex);
    mState = State::Running;
  }

  // LOG_DEBUG("Starting pipeline command: {} {}", programName, args.join(' '));
  if (first)
    emit startingPipeline(constructInfo());

  if (mCurrentGroup != group->name)
  {
    mCurrentGroup = group->name;
    emit startingGroup(constructInfo(), group->name);
  }

  emit startingProcess(constructInfo(), programName, args);
  process->start();
  process->closeWriteChannel();

  if (!process->waitForStarted())
  {
    // Usually onErrorOccurred(FailedToStart) has already reported terminal
    // failure; handle it here if Qt didn't deliver the signal.
    if (mRunningProcess && mRunningProcess->process == process && isRunning())
      startNextOrEnd(1, QProcess::NormalExit);

    return VoidResult::Failed("Command failed to start: {}", programName);
  }

  emit processStarted(constructInfo(), programName, args);
  return VoidResult();
}

void Pipeline::startNextOrEnd(int exitCode, QProcess::ExitStatus status)
{
  {
    std::unique_lock<std::mutex> lock(mStateMutex);
    if (mState == State::Aborting)
    {
      lock.unlock();
      finishAbort();
      return;
    }
  }

  if (!mRunningProcess)
    return;

  auto group = getGroup();
  if (!group)
    return;

  mRunningProcess->state = (exitCode == SUCCESS && status == QProcess::NormalExit) ? State::Done : State::Error;

  // Detach the finished process before queue progression; do not retain its
  // signals if this Pipeline is reused for another run.
  if (auto* process = mRunningProcess->process)
  {
    process->disconnect(this);
    if (process->parent() == this)
      process->deleteLater();
    mRunningProcess->process = nullptr;
  }

  if (exitCode != SUCCESS || status != QProcess::NormalExit)
  {
    const Info info = constructInfo();
    {
      std::unique_lock<std::mutex> lock(mStateMutex);
      mState = State::Idle;
    }
    clearGroups();
    emit finishedGroup(info, group->name, exitCode == SUCCESS ? 1 : exitCode, "Error");
    emit finishedLast(info, exitCode == SUCCESS ? 1 : exitCode, "Error");
    return;
  }

  if (group->getNextIndex() >= 0)
  {
    const auto started = start(group->name);
    if (!started && isRunning())
    {
      // FailedToStart may already have emitted finishedLast synchronously.
      const Info info = constructInfo();
      {
        std::unique_lock<std::mutex> lock(mStateMutex);
        mState = State::Idle;
      }
      clearGroups();
      emit finishedLast(info, 1, QString::fromStdString(started.ErrorMessage()));
    }
    return;
  }

  emit finishedGroup(constructInfo(), group->name, SUCCESS, "Success");
  // A listener may abort the pipeline from finishedGroup.
  if (!isRunning())
    return;

  // Find the next nonempty group, skipping empty trailing groups.
  for (int i = mGroupIndex + 1; i < (int)mGroups.size(); ++i)
  {
    if (mGroups.at(i)->getNextIndex() < 0)
      continue;
    mGroupIndex = i;
    const auto started = start(mGroups.at(i)->name);
    if (!started && isRunning())
    {
      // FailedToStart may already have emitted finishedLast synchronously.
      const Info info = constructInfo();
      {
        std::unique_lock<std::mutex> lock(mStateMutex);
        mState = State::Idle;
      }
      clearGroups();
      emit finishedLast(info, 1, QString::fromStdString(started.ErrorMessage()));
    }
    return;
  }

  const Info info = constructInfo();
  {
    std::unique_lock<std::mutex> lock(mStateMutex);
    mState = State::Idle;
  }
  clearGroups();
  emit finishedLast(info, SUCCESS, "Success");
}

bool Pipeline::handleInputData(QByteArray& data) const
{
  // Look for the DSR query: ESC [ 6 n
  const QByteArray dsrQuery = "\x1b[6n";
  if (data.contains(dsrQuery))
  {
    // Remove it from displayed output
    data.replace(dsrQuery, "");

    // Fake a reply: say cursor is at row 1, col 1
    QByteArray reply = "\x1b[1;1R";
    mRunningProcess->process->write(reply);
    return false;
  }

  // Remove all ansi codes
  // QString text = QString::fromLocal8Bit(data);
  // text.remove(ansiRe);
  return true;
}

void Pipeline::onReadyReadStandardOutput()
{
  if (!mRunningProcess || !mRunningProcess->process)
  {
    LOG_WARNING("Process ready to read stdout, but there are no processes running");
    return;
  }

  QByteArray data;
  mOutBuffer += mRunningProcess->process->readAllStandardOutput();
  filterOutput(mOutBuffer, data, mRunningProcess->filters);

  if (!data.isEmpty() && handleInputData(data))
    emit readyReadStandardOutput(data);
}

void Pipeline::onReadyReadStandardError()
{
  if (!mRunningProcess || !mRunningProcess->process)
  {
    LOG_WARNING("Process ready to read srderr, but there are no processes running");
    return;
  }

  QByteArray data;
  mErrorBuffer += mRunningProcess->process->readAllStandardError();
  filterOutput(mErrorBuffer, data, mRunningProcess->filters);

  if (!data.isEmpty() && handleInputData(data))
    emit readyReadStandardError(data);
}

void Pipeline::filterOutput(QByteArray& inputArray, QByteArray& outputArray, const QStringList& filters)
{
  while (true)
  {
    const auto index = inputArray.indexOf('\n');
    if (index < 0)
      break;

    const auto line = inputArray.left(index + 1);
    inputArray.remove(0, index + 1);

    const auto text = QString::fromUtf8(line);
    const bool filtered = maki::anyOf(filters, [&text](const auto& filter) { return text.contains(filter); });
    if (!filtered)
      outputArray += line;
  }
}

void Pipeline::onFinished(int exitCode, QProcess::ExitStatus status)
{
  if (!mRunningProcess || !mRunningProcess->process || sender() != mRunningProcess->process)
    return;

  {
    std::unique_lock<std::mutex> lock(mStateMutex);
    if (mState == State::Aborting)
    {
      lock.unlock();
      finishAbort();
      return;  // Never invoke callbacks or start another group after abort.
    }
  }

  const auto onFail = mRunningProcess->onFail;
  const auto callback = mRunningProcess->onFinish;
  if (callback && ((exitCode != SUCCESS && onFail == maki::OnFail::EXECUTE) || onFail == maki::OnFail::ALWAYS_EXECUTE))
    callback(exitCode, status);

  // A callback or signal observer might synchronously request cancellation.
  if (!mRunningProcess || sender() != mRunningProcess->process)
    return;

  emit finished(constructInfo(), exitCode, status);

  // An explicit CONTINUE policy only applies to a normal process exit.
  const int effectiveExit = (status == QProcess::NormalExit && onFail == maki::OnFail::CONTINUE) ? SUCCESS : exitCode;
  startNextOrEnd(effectiveExit, status);
}

void Pipeline::onErrorOccurred(QProcess::ProcessError error)
{
  if (!mRunningProcess || !mRunningProcess->process || sender() != mRunningProcess->process)
    return;

  {
    std::unique_lock<std::mutex> lock(mStateMutex);
    if (mState == State::Aborting)
      return;  // onFinished will deliver the abort terminal event.
  }

  QString errorMessage;
  switch (error)
  {
    case QProcess::FailedToStart:
      errorMessage = "Process failed to start";
      break;
    case QProcess::Crashed:
      errorMessage = "Process crashed";
      break;
    case QProcess::Timedout:
      errorMessage = "Process timed out";
      break;
    case QProcess::ReadError:
      errorMessage = "Could not read process output";
      break;
    case QProcess::WriteError:
      errorMessage = "Could not write process input";
      break;
    case QProcess::UnknownError:
      errorMessage = "Unknown process error";
      break;
  }

  emit errorOccurred(constructInfo(), error, errorMessage);

  if (error == QProcess::FailedToStart)
  {
    // No finished signal is guaranteed for FailedToStart. Terminate once.
    startNextOrEnd(1, QProcess::NormalExit);
  }
  // For Crashed, Qt emits finished() as well. For read/write errors, the
  // process may still be alive. Do NOT clearGroups() here.
}

Pipeline::Info Pipeline::constructInfo() const
{
  Info info;

  if (mRunningProcess && mRunningProcess->process)
  {
    const auto fileInfo = QFileInfo(mRunningProcess->process->program());
    info.current = fileInfo.fileName();
    info.currentPath = fileInfo.absolutePath();
  }

  for (const auto& g : mGroups)
  {
    GroupInfo groupInfo;
    groupInfo.name = g->name;
    for (const auto& p : g->processes)
    {
      ProcessInfo pInfo;
      pInfo.originalName = QString("%1 %2").arg(p->command, p->arguments.join(' '));
      pInfo.name = p->process ? pInfo.originalName : "Done";
      pInfo.status = p->state;
      groupInfo.processes.push_back(pInfo);
    }
    info.groupInfo.push_back(groupInfo);
  }

  return info;
}

QString Pipeline::getRunningTask(const GroupInfo& info)
{
  bool allDone = true;
  for (const auto& p : info.processes)
  {
    if (p.status == Pipeline::State::Running)
      return p.name;
    if (p.status == Pipeline::State::Error)
      return QString("Error");

    allDone = allDone && (p.status == Pipeline::State::Done);
  }

  return QString(allDone ? "Done" : "Waiting");
}

int Pipeline::getCompleteTasks(const GroupInfo& info)
{
  return maki::countIf<int>(info.processes, [](const auto& opt) { return opt.status == Pipeline::State::Done; });
}

bool Pipeline::tasksInError(const GroupInfo& info)
{
  return maki::anyOf(info.processes, [](const auto& opt) { return opt.status == Pipeline::State::Error; });
}

QWidget* Pipeline::progressWidget(bool subMenu) const
{
  return progressWidgetFromInfo(constructInfo(), subMenu);
}

QWidget* Pipeline::progressWidgetFromInfo(const Info& info, bool subMenu)
{
  QWidget* container = new QWidget();
  container->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  QVBoxLayout* layout = new QVBoxLayout(container);
  layout->setContentsMargins(subMenu ? 4 : 0, 0, 0, 0);
  layout->setSpacing(0);

  // For each group, we have
  for (const auto& group : info.groupInfo)
  {
    if (group.processes.isEmpty())
      continue;

    auto* row = new QWidget(container);
    row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto* rowLayout = new QVBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(4);

    // Header row: group name + count
    auto* header = new QWidget(row);
    header->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(4);

    auto* nameLabel = new oclero::qlementine::Label(group.name, header);
    nameLabel->setRole(subMenu ? oclero::qlementine::TextRole::H5 : oclero::qlementine::TextRole::H4);
    nameLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto completed = getCompleteTasks(group);
    auto total = group.processes.count();

    auto* countLabel = new oclero::qlementine::Label(QString("%1 / %2 tasks").arg(completed).arg(total), header);
    countLabel->setRole(subMenu ? oclero::qlementine::TextRole::Default : oclero::qlementine::TextRole::H5);

    headerLayout->addWidget(nameLabel);
    headerLayout->addStretch();
    headerLayout->addWidget(countLabel);

    // Progress bar
    auto* progress = new maki::ProgressBar(row);
    progress->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    progress->setRange(0, total);
    progress->setValue(completed);
    progress->setTextVisible(false);

    // Current task label
    auto currentTask = getRunningTask(group);
    if (currentTask == "Error")
    {
      progress->setError(true);
      progress->setValue(total);
    }

    auto* currentTaskLabel = new oclero::qlementine::Label(currentTask, row);
    currentTaskLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    currentTaskLabel->setWordWrap(false);
    currentTaskLabel->setRole(subMenu ? oclero::qlementine::TextRole::Default : oclero::qlementine::TextRole::H5);

    rowLayout->addWidget(header);
    rowLayout->addWidget(progress);
    rowLayout->addWidget(currentTaskLabel);

    layout->addWidget(row);
  }

  return container;
}
