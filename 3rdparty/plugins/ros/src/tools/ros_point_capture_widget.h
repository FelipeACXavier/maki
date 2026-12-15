#pragma once

#include <QByteArray>
#include <QString>
#include <QTemporaryDir>
#include <QWidget>

class QCheckBox;
class QCloseEvent;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QProcess;
class QPushButton;
class QShowEvent;
class QTableWidget;
class QTimer;

namespace maki
{
class IHostServices;

class RosPointCaptureWidget final : public QWidget
{
  Q_OBJECT

public:
  explicit RosPointCaptureWidget(IHostServices* services, const QString& mapFile, bool useSimTime, QWidget* parent = nullptr);
  ~RosPointCaptureWidget() override;

  void stopCapture();

protected:
  void showEvent(QShowEvent* event) override;
  void closeEvent(QCloseEvent* event) override;

private:
  void startCapture();
  void openRviz();
  void readPoints();
  void acceptPoint(const QString& frame, double x, double y, double z);
  void fail(const QString& message);
  void updateButtons();

  IHostServices* mServices;
  QProcess* mListener = nullptr;
  QProcess* mRviz = nullptr;
  QTimer* mStartupTimer = nullptr;
  QLineEdit* mPrefix = nullptr;
  QDoubleSpinBox* mHeading = nullptr;
  QCheckBox* mUseSimTime = nullptr;
  QPushButton* mStart = nullptr;
  QPushButton* mStop = nullptr;
  QLabel* mStatus = nullptr;
  QTableWidget* mCaptured = nullptr;

  QString mMapFile;
  QTemporaryDir mConfigDirectory;
  QString mTopic;
  QString mConfigFile;
  QByteArray mPending;
  QByteArray mListenerError;
  QByteArray mRvizError;
  bool mAutoStarted = false;
  bool mActive = false;
  bool mReady = false;
};
}  // namespace maki
