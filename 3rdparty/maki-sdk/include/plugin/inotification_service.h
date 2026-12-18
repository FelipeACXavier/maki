#pragma once

#include <QString>

namespace maki
{
enum class NotificationLevel
{
  Info,
  Warning,
  Error
};

class INotificationService
{
public:
  virtual ~INotificationService() = default;

  // Empty title uses the plugin's display name.
  virtual void show(NotificationLevel level, const QString& title, const QString& message) = 0;

  void info(const QString& message);
  void info(const QString& title, const QString& message);
  void warning(const QString& message);
  void warning(const QString& title, const QString& message);
  void error(const QString& message);
  void error(const QString& title, const QString& message);
};
}  // namespace maki
