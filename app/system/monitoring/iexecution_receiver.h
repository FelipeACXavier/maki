#pragma once

#include <QMetaType>
#include <QObject>

#include "execution_event.h"

Q_DECLARE_METATYPE(maki::ExecutionEvent)

namespace maki
{

class IExecutionReceiver : public QObject
{
  Q_OBJECT

public:
  using QObject::QObject;

  ~IExecutionReceiver() override = default;

  virtual bool start() = 0;
  virtual void stop() = 0;

  virtual bool isRunning() const = 0;

signals:
  void eventReceived(const maki::ExecutionEvent& event);
  void errorOccurred(const QString& message);
};

}  // namespace maki
