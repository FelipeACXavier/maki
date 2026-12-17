#include "licensing/axiom_licence_manager.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <utility>

#include "logging.h"
#include "url_helpers.h"

namespace
{
constexpr int PROCESS_TIMEOUT_MS = 10000;
constexpr int HTTP_TIMEOUT_MS = 15000;
constexpr int REFRESH_INTERVAL_MS = 60 * 60 * 1000;
const QString BASE = QStringLiteral("https://verum.com");

QString canonicalDirectory(const QString& path)
{
  const QFileInfo info(path);
  const auto canonical = info.canonicalFilePath();
  return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
}

bool sameDirectory(const QString& a, const QString& b)
{
  if (a.isEmpty() || b.isEmpty())
    return false;
#ifdef Q_OS_WIN
  return canonicalDirectory(a).compare(canonicalDirectory(b), Qt::CaseInsensitive) == 0;
#else
  return canonicalDirectory(a) == canonicalDirectory(b);
#endif
}

bool validFingerprint(const QString& fingerprint)
{
  static const QRegularExpression pattern(QStringLiteral("^[a-fA-F0-9]{64}$"));
  return pattern.match(fingerprint).hasMatch();
}

QDateTime dateFromJson(const QJsonObject& object, const QString& field)
{
  const auto value = object.value(field).toString();
  auto date = QDateTime::fromString(value, Qt::ISODateWithMs);
  if (!date.isValid())
    date = QDateTime::fromString(value, Qt::ISODate);
  return date;
}

QString statusMessage(const maki::AxiomLicenceManager::Status& status)
{
  if (status.valid)
    return QStringLiteral("Axiom licence is valid.");
  return status.error.isEmpty() ? QStringLiteral("No valid Axiom licence is installed.") : status.error;
}

// Fixed, non-sensitive messages: do not copy arbitrary server replies into logs.
QString refusalMessage(const QJsonObject& response)
{
  const auto error = response.value("error").toString();
  if (error == "machine_limit_exceeded")
    return QStringLiteral("Your Verum account has reached its device limit. Manage devices in your Verum account.");
  if (error == "machine_registration_failed")
    return QStringLiteral("Verum could not register this device. Please try again later.");
  if (error == "license_expired")
    return QStringLiteral("Your Verum licence has expired. Contact Verum to renew it.");
  if (error == "machine_unknown")
    return QStringLiteral("This device is no longer registered. Sign in to activate it again.");
  if (error == "suspended")
    return QStringLiteral("Your Verum licence is suspended. Contact Verum.");
  return QStringLiteral("Verum refused the licensing request.");
}
}  // namespace

namespace maki
{

// Stage the two files and retain the previous pair until Axiom has verified
// the result. Never write a lone certificate, and never follow a licence-file
// symlink. Individual renames are atomic on a local filesystem; the pair as
// a whole cannot be made crash-atomic without replacing its whole directory.
class AxiomLicenceManager::FileInstall
{
public:
  explicit FileInstall(const QString& directory)
      : mDirectory(directory)
  {
  }

  ~FileInstall()
  {
    if (!mDone)
      rollback();
  }

  bool install(const QString& certificate, const QString& key)
  {
    if (certificate.trimmed().isEmpty() || key.trimmed().isEmpty())
    {
      mError = "Verum did not return both licence files.";
      return false;
    }

    LOG_INFO("Installing file at: {}", mDirectory);
    const QFileInfo directoryInfo(mDirectory);
    if (directoryInfo.isSymLink() || (directoryInfo.exists() && !directoryInfo.isDir()))
    {
      mError = "The licence directory is not a regular directory.";
      return false;
    }

    const bool created = !directoryInfo.exists();
    if (!QDir().mkpath(mDirectory))
    {
      mError = "Could not create the licence directory.";
      return false;
    }
#ifndef Q_OS_WIN
    if (created && !QFile::setPermissions(mDirectory, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
    {
      mError = "Could not protect the licence directory.";
      return false;
    }
    const auto permissions = QFileInfo(mDirectory).permissions();
    if (permissions.testFlag(QFileDevice::WriteGroup) || permissions.testFlag(QFileDevice::WriteOther))
    {
      mError = "The licence directory is writable by other users. Select a private directory.";
      return false;
    }
#endif
    mStaging = std::make_unique<QTemporaryDir>(QDir(mDirectory).filePath(".maki-licence-XXXXXX"));
    if (!mStaging->isValid())
    {
      mError = "Could not create a private licence staging directory.";
      return false;
    }
#ifndef Q_OS_WIN
    if (!QFile::setPermissions(mStaging->path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
    {
      mError = "Could not protect the licence staging directory.";
      return false;
    }
#endif
    mItems[0].name = "license.lic";
    mItems[1].name = "license.key";
    const QByteArray contents[] = {certificate.toUtf8(), key.trimmed().toUtf8() + '\n'};

    // Write both replacement files before disturbing the previous pair.
    for (int i = 0; i < 2; ++i)
    {
      auto& item = mItems[i];
      const QFileInfo existing(target(item));
      if (existing.isSymLink() || (existing.exists() && !existing.isFile()))
      {
        mError = "An existing licence path is not a regular file.";
        return false;
      }
      QFile file(staged(item));
      if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
      {
        mError = "Could not stage a licence file.";
        return false;
      }
#ifndef Q_OS_WIN
      if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))
      {
        mError = "Could not protect a staged licence file.";
        return false;
      }
#endif
      if (file.write(contents[i]) != contents[i].size() || !file.flush())
      {
        mError = "Could not write a complete licence file.";
        return false;
      }
      file.close();
    }

    for (auto& item : mItems)
    {
      if (QFileInfo::exists(target(item)))
      {
        if (!QFile::rename(target(item), backup(item)))
        {
          mError = "Could not preserve the previous licence file.";
          return false;
        }
        item.backedUp = true;
      }
      if (!QFile::rename(staged(item), target(item)))
      {
        mError = "Could not install the new licence file.";
        return false;
      }
      item.installed = true;
#ifndef Q_OS_WIN
      if (!QFile::setPermissions(target(item), QFileDevice::ReadOwner))
      {
        mError = "Could not set private licence-file permissions.";
        return false;
      }
#endif
    }
    return true;
  }

  void commit()
  {
    mDone = true;
    // The staging directory holds the old files; they are no longer needed.
    mStaging.reset();
  }

  bool rollback()
  {
    if (mDone)
      return true;
    bool ok = true;
    if (mStaging && mStaging->isValid())
    {
      for (auto& item : mItems)
      {
        if (item.installed && !QFile::remove(target(item)))
        {
          ok = false;
          continue;  // Do not overwrite or discard the backup.
        }
        if (item.backedUp && !QFile::rename(backup(item), target(item)))
          ok = false;
      }
      if (!ok)
      {
        mStaging->setAutoRemove(false);
        mError += QStringLiteral(" Existing licence backup retained in %1.").arg(mStaging->path());
      }
    }
    mDone = true;
    return ok;
  }

  const QString& error() const
  {
    return mError;
  }

  const QString& directory() const
  {
    return mDirectory;
  }

private:
  struct Item
  {
    QString name;
    bool backedUp = false;
    bool installed = false;
  };

  QString target(const Item& item) const
  {
    return QDir(mDirectory).filePath(item.name);
  }

  QString staged(const Item& item) const
  {
    return QDir(mStaging->path()).filePath(item.name);
  }

  QString backup(const Item& item) const
  {
    return QDir(mStaging->path()).filePath(item.name + ".previous");
  }

  QString mDirectory;
  std::unique_ptr<QTemporaryDir> mStaging;
  Item mItems[2];
  bool mDone = false;
  QString mError;
};

AxiomLicenceManager::AxiomLicenceManager(QObject* parent)
    : QObject(parent)
    , mNetwork(this)
    , mPollTimer(this)
    , mRefreshTimer(this)
{
  mPollTimer.setSingleShot(true);
  connect(&mPollTimer, &QTimer::timeout, this, &AxiomLicenceManager::poll);
  mRefreshTimer.setInterval(REFRESH_INTERVAL_MS);
  connect(&mRefreshTimer, &QTimer::timeout, this, &AxiomLicenceManager::checkLicence);
}

AxiomLicenceManager::~AxiomLicenceManager()
{
  // Discard the ephemeral activation secret and restore an unfinished pair.
  stopPending();
  mInstall.reset();
}

void AxiomLicenceManager::configure(const QString& executable, bool autoRenew, const QString& licenceDirectory)
{
  if (mExecutable == executable && mAutoRenew == autoRenew && mConfiguredLicenceDirectory == licenceDirectory)
    return;

  LOG_INFO("Configuring Axiom license: {} {} {}", executable, autoRenew, licenceDirectory);
  cancel();

  mExecutable = executable;
  mAutoRenew = autoRenew;
  mConfiguredLicenceDirectory = licenceDirectory;

  mRefreshTimer.stop();
  setStatus({});

  if (!mExecutable.isEmpty())
  {
    mRefreshTimer.start();
    checkLicence();
  }
}

QString AxiomLicenceManager::licenceDirectory() const
{
  if (!mConfiguredLicenceDirectory.isEmpty())
    return QDir(mConfiguredLicenceDirectory).absolutePath();

  const auto overrideDir = qEnvironmentVariable("AXIOM_LICENCE_DIR");
  if (!overrideDir.isEmpty())
    return QDir(overrideDir).absolutePath();

  const auto home = qEnvironmentVariable("AXIOM_HOME");
  return QDir(home.isEmpty() ? QDir::homePath() : home).absoluteFilePath(".axiom/licence");
}

QProcessEnvironment AxiomLicenceManager::processEnvironment(const QString& licenceDirectory)
{
  auto env = QProcessEnvironment::systemEnvironment();
  if (!licenceDirectory.isEmpty())
    env.insert("AXIOM_LICENCE_DIR", QDir(licenceDirectory).absolutePath());
  else if (!mConfiguredLicenceDirectory.isEmpty())
    env.insert("AXIOM_LICENCE_DIR", QDir(mConfiguredLicenceDirectory).absolutePath());

  return env;
}

AxiomLicenceManager::Status AxiomLicenceManager::parseStatus(const QByteArray& output, int exitCode, QProcess::ExitStatus exitStatus)
{
  Status result;
  // Exit 3 is expected with an absent or invalid licence. Stdout still holds
  // the JSON, including the machine identity required to activate.
  if (exitStatus != QProcess::NormalExit || (exitCode != 0 && exitCode != 3))
  {
    result.error = "Axiom could not report its licence status.";
    return result;
  }

  QByteArray json = output.trimmed();
  auto document = QJsonDocument::fromJson(json);
  if (!document.isObject())
  {
    // Match the distributed extension: read the final non-empty JSON line,
    // allowing informational output above it.
    const auto lines = json.split('\n');
    if (!lines.isEmpty())
      document = QJsonDocument::fromJson(lines.last().trimmed());
  }

  if (!document.isObject() || !document.object().value("valid").isBool())
  {
    result.error = "Axiom returned an unrecognized licence status. Check that the selected installation supports JSON licence status.";
    return result;
  }

  const QJsonObject object = document.object();
  const auto machine = object.value("machine").toObject();
  result.available = true;
  result.valid = exitCode == 0 && object.value("valid").toBool();

  const auto fingerprint = machine.value("fingerprint").toString();
  if (validFingerprint(fingerprint))
    result.fingerprint = fingerprint.toLower();

  result.machineName = machine.value("name").toString();
  if (result.machineName.isEmpty())
    result.machineName = "unknown";

  result.licenceId = object.value("id").toString();
  result.source = object.value("source").toString();
  result.directory = object.value("directory").toString();
  result.fileIssued = dateFromJson(object, "file_issued");
  result.fileExpiry = dateFromJson(object, "file_expiry");
  result.expiry = dateFromJson(object, "expiry");
  result.error = object.value("error").toString();
  if (!result.valid && result.error.isEmpty())
    result.error = "No valid Axiom licence is installed.";

  if (!result.valid && result.fingerprint.isEmpty())
  {
    const auto error = object.value("machine_error").toString();
    if (!error.isEmpty())
      result.error += QStringLiteral(" Machine identity unavailable: %1").arg(error);
  }
  return result;
}

AxiomLicenceManager::Status AxiomLicenceManager::readStatus(const QString& executable)
{
  QProcess process;
  process.setProcessEnvironment(processEnvironment(mConfiguredLicenceDirectory));
  process.setProcessChannelMode(QProcess::SeparateChannels);
  process.start(executable, {"--output", "json", "licence", "status"});
  if (!process.waitForStarted(3000))
  {
    Status status;
    status.error = "Could not start Axiom. Check the installation and PATH.";
    return status;
  }
  if (!process.waitForFinished(PROCESS_TIMEOUT_MS))
  {
    process.kill();
    process.waitForFinished(1000);
    Status status;
    status.error = "Axiom licence status timed out.";
    return status;
  }
  return parseStatus(process.readAllStandardOutput(), process.exitCode(), process.exitStatus());
}

bool AxiomLicenceManager::isPersonalLicence() const
{
  // Do not modify a licence supplied by an installation or administrator.
  if (mStatus.source == "installation" || mStatus.source == "machine-wide")
    return false;
  if (!mStatus.directory.isEmpty())
    return sameDirectory(mStatus.directory, licenceDirectory());
  return !mStatus.valid;
}

bool AxiomLicenceManager::canActivate() const
{
  return !mExecutable.isEmpty() && mStatus.available && validFingerprint(mStatus.fingerprint) && isPersonalLicence();
}

bool AxiomLicenceManager::canRenew() const
{
  return canActivate() && mStatus.valid && !mStatus.licenceId.isEmpty() && !mStatus.directory.isEmpty();
}

bool AxiomLicenceManager::shouldAutoRenew() const
{
  if (!mAutoRenew || !canRenew() || !mStatus.fileExpiry.isValid())
    return false;

  // Mirror the nominal 30-day file TTL: start at day 20 (10 days left).
  // Scale the renewal window to shorter/longer TTLs if Axiom reports issued.
  qint64 window = 10 * 86400;
  if (mStatus.fileIssued.isValid())
  {
    const auto ttl = mStatus.fileIssued.secsTo(mStatus.fileExpiry);
    if (ttl > 0)
      window = std::max<qint64>(60, ttl / 3);
  }
  if (QDateTime::currentDateTimeUtc().secsTo(mStatus.fileExpiry) > window)
    return false;

  return mLastAutoRenewDay != QDate::currentDate() || mLastAutoRenewLicence != mStatus.licenceId;
}

void AxiomLicenceManager::setStatus(Status status)
{
  mStatus = std::move(status);
  emit statusChanged();
}

void AxiomLicenceManager::setBusy(bool busy)
{
  if (mBusy == busy)
    return;
  mBusy = busy;
  emit busyChanged(busy);
}

bool AxiomLicenceManager::begin(const QString& message)
{
  if (mBusy || mExecutable.isEmpty())
    return false;

  setBusy(true);
  emit progressChanged(message);
  return true;
}

void AxiomLicenceManager::stopPending()
{
  mPollTimer.stop();
  mSecret.clear();
  mActivationClock.invalidate();
  if (auto* reply = mReply.data())
  {
    mReply.clear();
    disconnect(reply, nullptr, this, nullptr);
    reply->abort();
    reply->deleteLater();
  }
  if (auto* process = mStatusProcess.data())
  {
    mStatusProcess.clear();
    disconnect(process, nullptr, this, nullptr);
    process->kill();
    process->deleteLater();
  }
}

void AxiomLicenceManager::finish(bool success, const QString& message)
{
  if (success)
    LOG_INFO("Axiom: {}", message);
  else
    LOG_WARNING("Axiom: {}", message);

  stopPending();
  setBusy(false);

  emit progressChanged(message);
  emit finished(success, message);
}

void AxiomLicenceManager::cancel()
{
  if (!mBusy)
    return;
  stopPending();
  QString message = "Axiom licence operation cancelled.";
  if (mInstall)
  {
    if (!mInstall->rollback())
      message += mInstall->error();
    mInstall.reset();
    // The displayed status may describe the staged file; refresh on demand.
    setStatus({});
  }
  finish(false, message);
}

void AxiomLicenceManager::readStatusAsync(StatusCallback callback)
{
  auto* process = new QProcess(this);
  mStatusProcess = process;
  process->setProcessChannelMode(QProcess::SeparateChannels);
  process->setProcessEnvironment(processEnvironment(mConfiguredLicenceDirectory));

  // Finish exactly once, including FailedToStart and a crashed child.
  auto complete = [this, process, callback = std::move(callback)](Status result) {
    if (mStatusProcess != process)
      return;
    mStatusProcess.clear();
    process->deleteLater();
    callback(std::move(result));
  };

  connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [process, complete](int code, QProcess::ExitStatus exitStatus) { complete(parseStatus(process->readAllStandardOutput(), code, exitStatus)); });
  connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart)
      return;
    Status result;
    result.error = "Could not start Axiom. Check the installation and PATH.";
    complete(std::move(result));
  });
  QTimer::singleShot(PROCESS_TIMEOUT_MS, process, [this, process, complete]() {
    if (mStatusProcess != process)
      return;
    Status result;
    result.error = "Axiom licence status timed out.";
    // Disconnect finished before killing so a late signal cannot win.
    disconnect(process, nullptr, this, nullptr);
    process->kill();
    complete(std::move(result));
  });
  process->start(mExecutable, {"--output", "json", "licence", "status"});
}

void AxiomLicenceManager::post(const QString& path, const QJsonObject& body, ReplyCallback callback)
{
  QNetworkRequest request{QUrl(BASE + path)};
  request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  request.setTransferTimeout(HTTP_TIMEOUT_MS);
  // No redirect is expected. In particular, never forward a secret or
  // licence identifier to a different origin.
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
  auto* reply = mNetwork.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
  mReply = reply;
  connect(reply, &QNetworkReply::finished, this, [this, reply, callback = std::move(callback)]() {
    if (mReply != reply)
      return;
    mReply.clear();
    const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto data = QJsonDocument::fromJson(reply->readAll()).object();
    const bool networkError = reply->error() != QNetworkReply::NoError;
    reply->deleteLater();
    callback(http, data, networkError);
  });
}

void AxiomLicenceManager::checkLicence()
{
  if (!begin("Checking Axiom licence..."))
    return;

  LOG_INFO("Checking Axiom license: {}", mConfiguredLicenceDirectory);
  readStatusAsync([this](Status status) {
    setStatus(std::move(status));
    if (shouldAutoRenew())
    {
      mLastAutoRenewDay = QDate::currentDate();
      mLastAutoRenewLicence = mStatus.licenceId;
      renewCurrentLicence();
      return;
    }
    finish(mStatus.valid, statusMessage(mStatus));
  });
}

void AxiomLicenceManager::activate()
{
  if (!begin("Reading this machine's Axiom identity..."))
    return;

  readStatusAsync([this](Status status) {
    setStatus(std::move(status));
    if (!canActivate())
    {
      finish(false, !mStatus.available
                      ? mStatus.error
                      : QStringLiteral("This licence or machine cannot be activated here. Check the machine identity or contact your licence administrator."));
      return;
    }
    authorize();
  });
}

void AxiomLicenceManager::authorize()
{
  emit progressChanged("Requesting a Verum activation session...");
  post("/api/device/authorize/", {{"fingerprint", mStatus.fingerprint}, {"name", mStatus.machineName}},
       [this](int http, const QJsonObject& response, bool networkError) {
         const auto secret = response.value("secret").toString();
         const auto code = response.value("code").toString();
         if (networkError || http < 200 || http >= 300 || secret.isEmpty() || code.isEmpty())
         {
           finish(false, http == 0 ? QStringLiteral("Could not reach Verum.") : refusalMessage(response));
           return;
         }

         mSecret = secret;
         // Honor the server's interval and expiry; guard unreasonable values.
         const int interval = response.value("interval").toInt(5);
         const int expiry = response.value("expires_in").toInt(1800);
         if (interval <= 0 || expiry <= 0 || interval > 1800 || expiry > 86400)
         {
           finish(false, "Verum returned an invalid activation interval or expiry.");
           return;
         }
         mPollIntervalMs = interval * 1000;
         mActivationLifetimeMs = qint64(expiry) * 1000;
         mActivationClock.start();

         QUrl login(BASE + "/api/account/login/");
         QUrlQuery query;
         query.addQueryItem("code", QString::fromLatin1(QUrl::toPercentEncoding(code)));
         login.setQuery(query);
         if (!maki::openUrl(login))
         {
           finish(false, "Could not open the Verum sign-in page in your browser.");
           return;
         }
         emit progressChanged("Waiting for you to sign in or register with Verum...");
         schedulePoll();
       });
}

void AxiomLicenceManager::schedulePoll()
{
  if (!mActivationClock.isValid())
    return;
  const auto remaining = mActivationLifetimeMs - mActivationClock.elapsed();
  if (remaining <= 0)
  {
    finish(false, "Axiom activation expired. Start a new activation.");
    return;
  }
  mPollTimer.start(int(std::min<qint64>(remaining, mPollIntervalMs)));
}

void AxiomLicenceManager::poll()
{
  if (!mActivationClock.isValid() || mActivationClock.elapsed() >= mActivationLifetimeMs)
  {
    finish(false, "Axiom activation expired. Start a new activation.");
    return;
  }
  post("/api/device/status/", {{"secret", mSecret}}, [this](int http, const QJsonObject& response, bool networkError) {
    if (!mActivationClock.isValid() || mActivationClock.elapsed() >= mActivationLifetimeMs)
    {
      finish(false, "Axiom activation expired. Start a new activation.");
      return;
    }
    const auto status = response.value("status").toString();
    const auto error = response.value("error").toString();
    if (http == 429 || status == "slow_down" || error == "slow_down")
    {
      // Do not undercut even a server-supplied interval greater than 30s.
      mPollIntervalMs = std::max(mPollIntervalMs, std::min(mPollIntervalMs * 2, 30000));
      emit progressChanged("Verum requested a slower activation polling rate.");
      schedulePoll();
    }
    else if (!networkError && http >= 200 && http < 300 && status == "confirmed")
    {
      mSecret.clear();
      mPollTimer.stop();
      mActivationClock.invalidate();
      installLicence(response);
    }
    else if (status == "expired" || status == "denied")
      finish(false, status == "expired" ? QStringLiteral("Axiom activation expired.") : QStringLiteral("Verum denied the activation."));
    else if (error == "machine_limit_exceeded" || error == "machine_registration_failed")
      finish(false, refusalMessage(response));
    else if (status == "pending" || status == "awaiting_confirmation")
    {
      emit progressChanged(status == "pending" ? QStringLiteral("Waiting for Verum sign-in...")
                                               : QStringLiteral("Check your inbox and confirm your Verum email address."));
      schedulePoll();
    }
    else if (http == 0 || http >= 500)
    {
      emit progressChanged("Verum is temporarily unreachable; retrying...");
      schedulePoll();
    }
    else
      finish(false, refusalMessage(response));
  });
}

void AxiomLicenceManager::renew()
{
  if (!begin("Checking licence before renewal..."))
    return;
  readStatusAsync([this](Status status) {
    setStatus(std::move(status));
    if (!canRenew())
    {
      finish(false, "Only a valid personal Axiom licence can be renewed here. Sign in again or contact your licence administrator.");
      return;
    }
    renewCurrentLicence();
  });
}

void AxiomLicenceManager::renewCurrentLicence()
{
  emit progressChanged("Renewing the Axiom licence file...");
  post("/api/license/ttl-renew/", {{"license_id", mStatus.licenceId}, {"fingerprint", mStatus.fingerprint}},
       [this](int http, const QJsonObject& response, bool networkError) {
         if (networkError || http < 200 || http >= 300)
         {
           finish(false, http == 0 || http >= 500 ? QStringLiteral("Could not renew the licence online. The existing licence was not changed.")
                                                  : refusalMessage(response));
           return;
         }

         installLicence(response);
       });
}

void AxiomLicenceManager::installLicence(const QJsonObject& response)
{
  const auto certificate = response.value("certificate").toString();
  const auto key = response.value("licenseKey").toString();

  if (certificate.isEmpty() || key.isEmpty())
  {
    finish(false, "Verum did not return a complete licence pair.");
    return;
  }

  if (!isPersonalLicence())
  {
    finish(false, "The active licence is managed by the installation or an administrator.");
    return;
  }

  emit progressChanged("Installing and validating the licence...");
  mInstall = std::make_unique<FileInstall>(licenceDirectory());
  if (!mInstall->install(certificate, key))
  {
    mInstall->rollback();
    const auto error = mInstall->error();
    mInstall.reset();
    finish(false, error);
    return;
  }

  readStatusAsync([this](Status status) {
    if (status.valid && mInstall && sameDirectory(status.directory, mInstall->directory()))
    {
      mInstall->commit();
      mInstall.reset();
      setStatus(std::move(status));
      finish(true, "Axiom licence installed and validated.");
      return;
    }

    QString message = "Axiom did not validate the new licence in the expected directory.";
    if (mInstall && !mInstall->rollback())
      message += mInstall->error();

    mInstall.reset();

    // Read again so the UI accurately reflects the previous restored pair.
    readStatusAsync([this, message](Status restored) {
      setStatus(std::move(restored));
      finish(false, message);
    });
  });
}

}  // namespace maki
