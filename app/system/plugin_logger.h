#pragma once

#include <QPointer>
#include <QString>

#include "plugin/ilogger.h"

class LogTableWidget;

// A plugin-scoped logger. The table and application must outlive all
// plugin calls. The plugin manager stops and joins workers before unloading.
class PluginLogger final : public maki::ILogger
{
public:
  PluginLogger(const QString& pluginId, const QString& pluginName, LogTableWidget& table);

protected:
  void write(maki::LogRecord record) override;

private:
  QString mSource;
  QPointer<LogTableWidget> mTable;
};
