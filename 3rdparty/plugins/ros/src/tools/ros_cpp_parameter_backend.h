#pragma once

#include <QJsonObject>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>

#include <optional>

namespace maki
{

// The ROS context, executor, node and clients are owned exclusively by run().
// No ROS operations take place on the GUI thread.
class RosCppParameterBackend final : public QThread
{
  Q_OBJECT
public:
  explicit RosCppParameterBackend(QObject* parent = nullptr);
  ~RosCppParameterBackend() override;
  bool submit(const QJsonObject& request);
  void stop();

signals:
  void responseReady(const QJsonObject& response);
  void initializationFailed(const QString& reason);

protected:
  void run() override;

private:
  QMutex mMutex;
  QWaitCondition mWake;
  std::optional<QJsonObject> mPending;
  bool mStopping = false;
};

}  // namespace maki
