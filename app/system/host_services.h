#pragma once

#include <QObject>
#include <memory>

#include "focus_properties.h"
#include "plugin/ihost_services.h"
#include "plugin_control_tracker.h"
#include "plugin_logger.h"
#include "plugin_notification_service.h"

class PluginUIService;
class LogTableWidget;
class NotificationManager;

class HostServices final : public QObject, public maki::IHostServices
{
  Q_OBJECT

public:
  // Owned by one plugin-manager entry, not by both a QObject parent
  // and a smart pointer. All shared host objects must outlive the facade.
  HostServices(const QString& pluginId, const QString& pluginName, const QString& root, IDocument& document, maki::ITraceabilityService& traceability,
               std::unique_ptr<PluginUIService> ui, LogTableWidget& logTable, NotificationManager& notifications);
  ~HostServices() override;

  IDocument* document() const override;
  maki::IUI* ui() const override;
  maki::ILogger* logger() const override;
  maki::INotificationService* notifications() const override;
  maki::ITraceabilityService* traceability() const override;
  QString projectRoot() const override;

  void verificationOnNode(const QString& nodeId, const QString& flowId, Types::VerificationStatus status, const QString& message) override;
  void errorOnNode(const QString& nodeId, const QString& flowId, const QString& message) override;
  void simulateOnNode(const QString& nodeId, const QString& flowId, maki::SimulationProperties properties) override;

  // Host-only lifecycle operation. Do this before the plugin is destroyed.
  void beginUiShutdown();
  void destroyDialogs();
  void destroySimulationControls();

signals:
  void onFocusOnNode(const QString& nodeId, const QString& flowId, const maki::FocusProperties& properties);

private:
  IDocument& mDocument;
  maki::ITraceabilityService& mTraceability;
  QString mRoot;
  std::unique_ptr<PluginUIService> mUI;
  // Mutable because IHostServices has const accessors to mutable services.
  mutable PluginLogger mLogger;
  mutable PluginNotificationService mNotifications;
  PluginControlTracker mSimulationControls;
  bool mClosingUi = false;
};
