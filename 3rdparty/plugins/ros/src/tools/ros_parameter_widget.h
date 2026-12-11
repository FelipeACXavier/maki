#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QWidget>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QProcess;
class QTimer;

namespace maki
{

#ifdef MAKI_HAS_RCLCPP
class RosCppParameterBackend;
#endif

class RosParameterWidget final : public QWidget
{
  Q_OBJECT

public:
  explicit RosParameterWidget(bool native, QWidget* parent = nullptr);
  ~RosParameterWidget() override;

private:
  enum class Operation { None, List, Set };

  bool mNative;
#ifdef MAKI_HAS_RCLCPP
  RosCppParameterBackend* mCppBackend = nullptr;
  bool mUseCpp = false;
  QJsonObject mCppRequest;
#endif
  Operation mOperation = Operation::None;
  bool mTimedOut = false;
  QByteArray mOutput;
  QByteArray mErrors;
  QProcess* mProcess = nullptr;
  QTimer* mTimeout = nullptr;
  QTreeWidget* mTree = nullptr;
  QLineEdit* mFilter = nullptr;
  QPlainTextEdit* mValue = nullptr;
  QPushButton* mRefresh = nullptr;
  QPushButton* mApply = nullptr;
  QLabel* mSelection = nullptr;
  QLabel* mDetails = nullptr;
  QLabel* mStatus = nullptr;
  QLabel* mBackendLabel = nullptr;
  QByteArray mScript;
  QString mSelectedNode;
  QString mSelectedParameter;

  void refresh();
  void apply();
  void filter(const QString& text);
  void selectionChanged();
  void updateControls();
  void run(Operation operation, const QJsonObject& request);
  void processFinished(int exitCode);
  void handleResponse(const QJsonObject& response);
  void fail(const QString& message);
  void populate(const QJsonObject& response);
  void setStatus(const QString& message, bool error = false);
};

}  // namespace maki
