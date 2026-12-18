#include "plugin/inotification_service.h"

namespace maki
{
void INotificationService::info(const QString& message)
{
  info({}, message);
}

void INotificationService::info(const QString& title, const QString& message)
{
  show(NotificationLevel::Info, title, message);
}

void INotificationService::warning(const QString& message)
{
  warning({}, message);
}

void INotificationService::warning(const QString& title, const QString& message)
{
  show(NotificationLevel::Warning, title, message);
}

void INotificationService::error(const QString& message)
{
  error({}, message);
}

void INotificationService::error(const QString& title, const QString& message)
{
  show(NotificationLevel::Error, title, message);
}
}  // namespace maki
