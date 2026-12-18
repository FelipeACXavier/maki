#include "plugin_notification_service.h"

#include <QMetaObject>
#include <QThread>

#include "plugin/ilogger.h"
#include "widgets/notification_manager.h"

namespace
{
logging::LogLevel toHostLevel(maki::NotificationLevel level)
{
  switch (level)
  {
    case maki::NotificationLevel::Info:
      return logging::LogLevel::Info;
    case maki::NotificationLevel::Warning:
      return logging::LogLevel::Warning;
    case maki::NotificationLevel::Error:
      return logging::LogLevel::Error;
  }
  return logging::LogLevel::Error;
}
}  // namespace

PluginNotificationService::PluginNotificationService(const QString& pluginName, NotificationManager& manager, maki::ILogger& logger)
    : mPluginName(pluginName.constData(), pluginName.size())
    , mManager(&manager)
    , mLogger(logger)
{
}

void PluginNotificationService::show(maki::NotificationLevel level, const QString& title, const QString& message)
{
  // Force a copy: a QStringLiteral can point into an unloadable .so/.dll.
  const QString header = title.isEmpty() ? mPluginName : QString("%1: %2").arg(mPluginName, title);
  const QString body(message.constData(), message.size());

  // Preserve MAKI's policy that notifications are also logged, exactly once.
  // The existing global notification stream is deliberately not used.
  const auto logMessage = maki::LogMessage("{}: {}");
  switch (level)
  {
    case maki::NotificationLevel::Info:
      mLogger.info(logMessage, header, body);
      break;
    case maki::NotificationLevel::Warning:
      mLogger.warning(logMessage, header, body);
      break;
    case maki::NotificationLevel::Error:
      mLogger.error(logMessage, header, body);
      break;
  }

  auto* manager = mManager.data();
  if (!manager)
    return;

  auto deliver = [manager, level = toHostLevel(level), header, body] { manager->showNotification(header, body, level); };

  if (QThread::currentThread() == manager->thread())
    deliver();
  else
    QMetaObject::invokeMethod(manager, std::move(deliver), Qt::QueuedConnection);
}
