#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "licensing/axiom_licence_manager.h"

using maki::AxiomLicenceManager;

namespace
{
const QString FINGERPRINT(64, QLatin1Char('a'));

QByteArray fixture(bool valid)
{
  const QJsonObject machine{
    {"fingerprint", FINGERPRINT},
    {"name", QStringLiteral("test-machine")},
  };
  const QJsonObject status{
    {"valid", valid},
    {"source", QStringLiteral("user")},
    {"directory", QStringLiteral("/home/test/.axiom/licence")},
    {"machine", machine},
    {"id", QStringLiteral("example-licence-id")},
    {"file_issued", QStringLiteral("2026-12-01T12:00:00Z")},
    {"file_expiry", QStringLiteral("2026-12-31T12:00:00Z")},
    {"expiry", QStringLiteral("2027-12-31T12:00:00Z")},
  };
  return QJsonDocument(status).toJson(QJsonDocument::Compact);
}
}  // namespace

class TestAxiomLicenceManager : public QObject
{
  Q_OBJECT

private slots:
  void validStatus();
  void missingLicenceStillReportsIdentity();
  void rejectsInvalidOutput();
  void respectsAxiomExitStatus();
  void acceptsInformationalOutput();
  void asynchronousLocalCheck();
};

void TestAxiomLicenceManager::validStatus()
{
  const auto status = AxiomLicenceManager::parseStatus(fixture(true), 0, QProcess::NormalExit);
  QVERIFY(status.available);
  QVERIFY(status.valid);
  QCOMPARE(status.fingerprint, FINGERPRINT);
  QCOMPARE(status.machineName, QStringLiteral("test-machine"));
  QCOMPARE(status.licenceId, QStringLiteral("example-licence-id"));
  QCOMPARE(status.directory, QStringLiteral("/home/test/.axiom/licence"));
  QVERIFY(status.fileExpiry.isValid());
  QVERIFY(status.expiry.isValid());
}

void TestAxiomLicenceManager::missingLicenceStillReportsIdentity()
{
  const auto status = AxiomLicenceManager::parseStatus(fixture(false), 3, QProcess::NormalExit);
  QVERIFY(status.available);
  QVERIFY(!status.valid);
  QCOMPARE(status.fingerprint, FINGERPRINT);
}

void TestAxiomLicenceManager::rejectsInvalidOutput()
{
  QVERIFY(!AxiomLicenceManager::parseStatus("not json", 3, QProcess::NormalExit).available);
  QVERIFY(!AxiomLicenceManager::parseStatus("{}", 0, QProcess::NormalExit).available);

  const auto missingIdentity = AxiomLicenceManager::parseStatus(
      R"({"valid":false,"machine":{"fingerprint":"bad","name":"test"}})", 3, QProcess::NormalExit);
  QVERIFY(missingIdentity.available);
  QVERIFY(missingIdentity.fingerprint.isEmpty());
}

void TestAxiomLicenceManager::respectsAxiomExitStatus()
{
  QVERIFY(!AxiomLicenceManager::parseStatus(fixture(true), 3, QProcess::NormalExit).valid);
  QVERIFY(!AxiomLicenceManager::parseStatus(fixture(true), 2, QProcess::NormalExit).available);
  QVERIFY(!AxiomLicenceManager::parseStatus(fixture(true), 0, QProcess::CrashExit).available);
}

void TestAxiomLicenceManager::acceptsInformationalOutput()
{
  const auto status = AxiomLicenceManager::parseStatus("tool information\n" + fixture(true) + "\n\n", 0,
                                                       QProcess::NormalExit);
  QVERIFY(status.available);
  QVERIFY(status.valid);
}

void TestAxiomLicenceManager::asynchronousLocalCheck()
{
#ifndef Q_OS_UNIX
  QSKIP("The fixture executable is a POSIX shell script; parser tests are platform-independent.");
#else
  QTemporaryDir directory;
  QVERIFY(directory.isValid());
  QFile exe(directory.filePath("fake-axiom"));
  QVERIFY(exe.open(QIODevice::WriteOnly | QIODevice::NewOnly));
  const QByteArray script = "#!/bin/sh\nprintf '%s\\n' '" + fixture(false) + "'\nexit 3\n";
  QCOMPARE(exe.write(script), qint64(script.size()));
  exe.close();
  QVERIFY(exe.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));

  AxiomLicenceManager manager;
  QSignalSpy finished(&manager, &AxiomLicenceManager::finished);
  // No network access: only a local fake status command, renewal disabled.
  manager.configure(exe.fileName(), false);
  QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 12000);
  QVERIFY(manager.status().available);
  QVERIFY(!manager.status().valid);
  QCOMPARE(manager.status().fingerprint, FINGERPRINT);
  QVERIFY(!manager.isBusy());
  manager.configure({});
#endif
}

// Core application is sufficient: the tests never open a browser or GUI.
QTEST_GUILESS_MAIN(TestAxiomLicenceManager)
#include "tst_axiom_licence_manager.moc"
