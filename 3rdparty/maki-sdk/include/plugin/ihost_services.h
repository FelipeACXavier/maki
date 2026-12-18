#pragma once

#include <QColor>
#include <QString>

#include "control_properties.h"
#include "control_widget.h"
#include "idocument.h"
#include "ilogger.h"
#include "inotification_service.h"
#include "iui.h"
#include "trace/itraceability_service.h"
#include "types.h"

namespace maki
{
// Non-owning access to host services, valid until the plugin is destroyed.
// No contribution registration is exposed through this facade.
class IHostServices
{
public:
  virtual ~IHostServices() = default;

  virtual IDocument* document() const = 0;
  virtual IUI* ui() const = 0;
  virtual ILogger* logger() const = 0;
  virtual INotificationService* notifications() const = 0;
  virtual ITraceabilityService* traceability() const = 0;
  virtual QString projectRoot() const = 0;

  virtual void verificationOnNode(const QString& nodeId, const QString& flowId, Types::VerificationStatus status, const QString& message) = 0;
  virtual void errorOnNode(const QString& nodeId, const QString& flowId, const QString& message) = 0;
  // GUI thread only. Widget lifetime must be managed before plugin unload.
  virtual void simulateOnNode(const QString& nodeId, const QString& flowId, SimulationProperties options) = 0;
};
}  // namespace maki
