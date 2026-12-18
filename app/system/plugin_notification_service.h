#pragma once

#include <QPointer>
#include <QString>

#include "plugin/inotification_service.h"

class NotificationManager;

namespace maki
{
class ILogger;
}

class PluginNotificationService final : public maki::INotificationService
{
public:
  PluginNotificationService(const QString& pluginName, NotificationManager& manager, maki::ILogger& logger);

  void show(maki::NotificationLevel level, const QString& title, const QString& message) override;

private:
  QString mPluginName;
  QPointer<NotificationManager> mManager;
  maki::ILogger& mLogger;
};
