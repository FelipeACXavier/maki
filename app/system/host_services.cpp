#include "host_services.h"

#include <QCoreApplication>
#include <QEvent>
#include <QMetaObject>
#include <QThread>
#include <utility>

#include "plugin_ui_service.h"

namespace
{
QString ownedString(const QString& value)
{
  return value.isNull() ? QString{} : QString(value.constData(), value.size());
}
}  // namespace

HostServices::HostServices(const QString& pluginId, const QString& pluginName, const QString& root, IDocument& document,
                           maki::ITraceabilityService& traceability, std::unique_ptr<PluginUIService> ui, LogTableWidget& logTable,
                           NotificationManager& notifications)
    : mDocument(document)
    , mTraceability(traceability)
    , mRoot(ownedString(root))
    , mUI(std::move(ui))
    , mLogger(pluginId, pluginName, logTable)
    , mNotifications(pluginName.isEmpty() ? pluginId : pluginName, notifications, mLogger)
{
  Q_ASSERT(mUI);
}

HostServices::~HostServices() = default;

IDocument* HostServices::document() const
{
  return &mDocument;
}

maki::IUI* HostServices::ui() const
{
  return mUI.get();
}

maki::ILogger* HostServices::logger() const
{
  return &mLogger;
}

maki::INotificationService* HostServices::notifications() const
{
  return &mNotifications;
}

maki::ITraceabilityService* HostServices::traceability() const
{
  return &mTraceability;
}

QString HostServices::projectRoot() const
{
  return mRoot;
}

void HostServices::verificationOnNode(const QString& nodeId, const QString& flowId, Types::VerificationStatus status, const QString& message)
{
  auto deliver = [this, node = ownedString(nodeId), flow = ownedString(flowId), status, message = ownedString(message)] {
    emit onFocusOnNode(node, flow, maki::FocusProperties::fromVerificationResult(status, message));
  };

  if (QThread::currentThread() == thread())
    deliver();
  else
    QMetaObject::invokeMethod(this, std::move(deliver), Qt::QueuedConnection);
}

void HostServices::errorOnNode(const QString& nodeId, const QString& flowId, const QString& message)
{
  auto deliver = [this, node = ownedString(nodeId), flow = ownedString(flowId), message = ownedString(message)] {
    emit onFocusOnNode(node, flow, maki::FocusProperties::fromErrorMessage(message));
  };

  if (QThread::currentThread() == thread())
    deliver();
  else
    QMetaObject::invokeMethod(this, std::move(deliver), Qt::QueuedConnection);
}

void HostServices::simulateOnNode(const QString& nodeId, const QString& flowId, maki::SimulationProperties properties)
{
  Q_ASSERT(QThread::currentThread() == thread());

  if (mClosingUi)
  {
    // Reject new UI during teardown. The widget's
    // ownership was transferred to MAKI.
    delete properties.widget;
    return;
  }

  mSimulationControls.track(properties.widget);

  emit onFocusOnNode(ownedString(nodeId), ownedString(flowId), maki::FocusProperties::fromSimulation(properties));
}

void HostServices::beginUiShutdown()
{
  mClosingUi = true;

  // Prevent further focus and feedback signals.
  blockSignals(true);

  // Remove pending queued service calls.
  QCoreApplication::removePostedEvents(this, QEvent::MetaCall);
}

void HostServices::destroyDialogs()
{
  if (mUI)
    mUI->destroyDialogs();
}

void HostServices::destroySimulationControls()
{
  mSimulationControls.clear();
}
