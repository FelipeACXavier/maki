#include "plugin_logger.h"

#include <QMetaObject>
#include <QThread>

#include "logging.h"
#include "widgets/log_table_widget.h"

namespace
{
logging::LogLevel toHostLevel(maki::LogLevel level)
{
  switch (level)
  {
    case maki::LogLevel::Trace: return logging::LogLevel::Trace;
    case maki::LogLevel::Debug: return logging::LogLevel::Debugging;
    case maki::LogLevel::Info: return logging::LogLevel::Info;
    case maki::LogLevel::Warning: return logging::LogLevel::Warning;
    case maki::LogLevel::Error: return logging::LogLevel::Error;
  }

  return logging::LogLevel::Error;
}
}  // namespace

PluginLogger::PluginLogger(const QString& pluginId, const QString& pluginName,
                           LogTableWidget& table)
    : mSource(pluginName.isEmpty() || pluginName == pluginId
                ? QString(pluginId.constData(), pluginId.size())
                : QString("%1 [%2]").arg(pluginName, pluginId))
    , mTable(&table)
{
}

void PluginLogger::write(maki::LogRecord record)
{
  auto* table = mTable.data();
  if (!table)
    return;

  const auto level = toHostLevel(record.level);

  // The lambda is compiled in MAKI, captures only host-owned values,
  // and is delivered to the host-owned log table, never to plugin code.
  auto deliver = [table, level, source = mSource,
                  file = QString::fromStdString(record.file),
                  line = static_cast<uint32_t>(record.line),
                  message = QString::fromStdString(record.message)] {
    // Read the application's current threshold on its owning GUI thread.
    if (level <= logging::gMinLogLevel)
      table->append(level, source, file, line, message);
  };

  if (QThread::currentThread() == table->thread())
    deliver();
  else
    QMetaObject::invokeMethod(table, std::move(deliver), Qt::QueuedConnection);
}
