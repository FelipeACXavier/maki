#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QRegularExpression>
#include <QString>

#include "logging.h"

class LogTableWidget;
class Pipeline;

// Routes output of one Pipeline (one action runner) into LogTableWidget.
// This object is parented to the runner; it never owns the runner or the table.
class ProcessLogBridge final : public QObject
{
public:
  ProcessLogBridge(Pipeline* runner, LogTableWidget* table, const QString& source, const QString& actionId, const QString& nodeId);
  ~ProcessLogBridge() override;

private:
  static constexpr qsizetype MaxPendingBytes = 16 * 1024;

  QPointer<LogTableWidget> mTable;
  QString mSource;
  QString mOrigin;
  QByteArray mStdout;
  QByteArray mStderr;

  void receive(QByteArray& pending, const QByteArray& chunk, bool isStderr);
  void flush(QByteArray& pending, bool isStderr);
  void appendLine(const QByteArray& line, bool isStderr);
  void append(logging::LogLevel level, const QString& message);
};
