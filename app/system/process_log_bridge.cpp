#include "process_log_bridge.h"

#include <QProcess>
#include <QStringList>

#include "pipeline/pipeline.h"
#include "widgets/log_table_widget.h"

ProcessLogBridge::ProcessLogBridge(Pipeline* runner, LogTableWidget* table, const QString& source, const QString& actionId, const QString& nodeId)
    : QObject(runner)
    , mTable(table)
    , mSource(source)
    , mOrigin(actionId)
{
  Q_ASSERT(runner);

  // Each Pipeline owns its own process queue; each bridge owns its own output
  // buffers. Output from concurrent runners cannot accidentally mix.
  connect(runner, &Pipeline::readyReadStandardOutput, this, [this](const QByteArray& data) { receive(mStdout, data, false); });
  connect(runner, &Pipeline::readyReadStandardError, this, [this](const QByteArray& data) { receive(mStderr, data, true); });
  connect(runner, &Pipeline::startingProcess, this, [this](const Pipeline::Info&, const QString& program, const QStringList& arguments) {
    append(logging::LogLevel::Info, QString("$ %1 %2").arg(program, arguments.join(' ')));
  });

  connect(runner, &Pipeline::finished, this, [this](const Pipeline::Info&, int exitCode, QProcess::ExitStatus status) {
    // Make sure messages printed without a final newline appear before
    // the process completion message.
    flush(mStdout, false);
    flush(mStderr, true);

    const bool success = exitCode == 0 && status == QProcess::NormalExit;
    append(success ? logging::LogLevel::Info : logging::LogLevel::Error,
           QString("Process finished (exit code: %1, status: %2)").arg(exitCode).arg(status == QProcess::NormalExit ? QString("normal") : QString("crashed")));
  });

  connect(runner, &Pipeline::errorOccurred, this,
          [this](const Pipeline::Info&, QProcess::ProcessError, const QString& message) { append(logging::LogLevel::Error, message); });

  connect(runner, &Pipeline::finishedLast, this, [this](const Pipeline::Info&, int exitCode, const QString& message) {
    flush(mStdout, false);
    flush(mStderr, true);
    append(exitCode == 0 ? logging::LogLevel::Info : logging::LogLevel::Error,
           QString("Action process queue finished: %1").arg(message.isEmpty() ? QString::number(exitCode) : message));
  });
}

ProcessLogBridge::~ProcessLogBridge()
{
  // Also cover runners destroyed during cancellation or startup failure.
  flush(mStdout, false);
  flush(mStderr, true);
}

void ProcessLogBridge::receive(QByteArray& pending, const QByteArray& chunk, bool isStderr)
{
  pending.append(chunk);
  qsizetype pos = -1;
  while ((pos = pending.indexOf('\n')) >= 0)
  {
    const QByteArray line = pending.left(pos);
    pending.remove(0, pos + 1);
    appendLine(line, isStderr);
  }

  // Protect the UI from subprocesses that never write newlines.
  while (pending.size() > MaxPendingBytes)
  {
    const QByteArray line = pending.left(MaxPendingBytes);
    pending.remove(0, MaxPendingBytes);
    appendLine(line, isStderr);
  }
}

void ProcessLogBridge::flush(QByteArray& pending, bool isStderr)
{
  if (pending.isEmpty())
    return;

  appendLine(pending, isStderr);
  pending.clear();
}

void ProcessLogBridge::appendLine(const QByteArray& line, bool isStderr)
{
  static const QRegularExpression ansiCsi(QString(R"(\x1B\[[0-?]*[ -/]*[@-~])"));

  QString message = QString::fromUtf8(line);
  message.remove(ansiCsi);
  message.remove(QLatin1Char('\r'));
  message = message.trimmed();
  if (!message.isEmpty())
    append(isStderr ? logging::LogLevel::Warning : logging::LogLevel::Info, message);
}

void ProcessLogBridge::append(logging::LogLevel level, const QString& message)
{
  if (!mTable)
    return;

  // No global logging::gSourceName mutation: every entry has explicit origin.
  mTable->append(level, mSource, mOrigin, 0, message);
}
