#pragma once

#include <QDate>
#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <functional>
#include <memory>

namespace maki
{

// Axiom remains the authority on whether a licence is valid. This class
// handles device authorization, installation and renewal, not cryptography.
class AxiomLicenceManager final : public QObject
{
  Q_OBJECT

public:
  struct Status
  {
    bool available = false;  // Axiom returned a recognized status document
    bool valid = false;
    QString fingerprint;
    QString machineName;
    QString licenceId;
    QString source;
    QString directory;
    QDateTime fileIssued;
    QDateTime fileExpiry;
    QDateTime expiry;
    QString error;
  };

  explicit AxiomLicenceManager(QObject* parent = nullptr);
  ~AxiomLicenceManager() override;

  // An empty executable disables the manager (legacy Dezyne mode).
  void configure(const QString& executable, bool autoRenew = true, const QString& licenceDirectory = {});
  QString licenceDirectory() const;
  QProcessEnvironment processEnvironment(const QString& licenceDirectory = {});

  const Status& status() const
  {
    return mStatus;
  }

  bool isBusy() const
  {
    return mBusy;
  }

  const QString& executable() const
  {
    return mExecutable;
  }

  bool canActivate() const;
  bool canRenew() const;

  // Bounded, synchronous local check for a pipeline preflight. Use the async
  // checkLicence() in UI code. It does not contact the registration server.
  Status readStatus(const QString& executable);
  static Status parseStatus(const QByteArray& output, int exitCode, QProcess::ExitStatus exitStatus);

public slots:
  void checkLicence();
  void activate();
  void renew();
  void cancel();

signals:
  void statusChanged();
  void busyChanged(bool busy);
  void progressChanged(const QString& message);
  void finished(bool success, const QString& message);

private:
  class FileInstall;
  using StatusCallback = std::function<void(Status)>;
  using ReplyCallback = std::function<void(int, const QJsonObject&, bool)>;

  void setBusy(bool busy);
  void setStatus(Status status);
  bool begin(const QString& message);
  void finish(bool success, const QString& message);
  void stopPending();
  void readStatusAsync(StatusCallback callback);
  void post(const QString& path, const QJsonObject& body, ReplyCallback callback);
  void authorize();
  void schedulePoll();
  void poll();
  void renewCurrentLicence();
  void installLicence(const QJsonObject& response);
  bool isPersonalLicence() const;
  bool shouldAutoRenew() const;

  QString mExecutable;
  Status mStatus;
  bool mBusy = false;
  bool mAutoRenew = true;
  QNetworkAccessManager mNetwork;
  QPointer<QNetworkReply> mReply;
  QPointer<QProcess> mStatusProcess;
  QTimer mPollTimer;
  QTimer mRefreshTimer;
  QElapsedTimer mActivationClock;
  qint64 mActivationLifetimeMs = 0;
  int mPollIntervalMs = 5000;
  QString mSecret;  // Per-activation only; never logged or persisted
  QDate mLastAutoRenewDay;
  QString mLastAutoRenewLicence;
  std::unique_ptr<FileInstall> mInstall;
  QString mConfiguredLicenceDirectory;
};

}  // namespace maki
