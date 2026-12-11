#pragma once

#include "ros_graph_model.h"

#include <QWidget>
#include <QJsonObject>

class QCheckBox;
class QGraphicsScene;
class QGraphicsView;
class QLabel;
class QLineEdit;
class QProcess;
class QPushButton;
class QTabBar;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace maki
{
#ifdef MAKI_HAS_RCLCPP
class RosCppParameterBackend;
#endif

class RosGraphWidget final : public QWidget
{
  Q_OBJECT
public:
  explicit RosGraphWidget(bool native, QWidget* parent = nullptr);
  ~RosGraphWidget() override;

private:
  void refresh();
  void acceptSnapshot(const QJsonObject& response);
  void fail(const QString& message);
  void rebuild();
  void drawSelection();
  void fitDiagram();

  bool mNative;
  bool mBusy = false;
  bool mTimedOut = false;
  bool mHaveSnapshot = false;
  QByteArray mScript;
  QString mSnapshotStatus;
  QString mLastError;
  QJsonObject mSnapshot;
  RosGraphModel mGraph;
  QProcess* mProcess = nullptr;
  QTimer* mTimeout = nullptr;
  QTimer* mAutoTimer = nullptr;
  QPushButton* mRefresh = nullptr;
  QLineEdit* mSearch = nullptr;
  QCheckBox* mInternal = nullptr;
  QCheckBox* mAuto = nullptr;
  QTabBar* mTabs = nullptr;
  QTreeWidget* mTree = nullptr;
  QGraphicsScene* mScene = nullptr;
  QGraphicsView* mView = nullptr;
  QLabel* mStatus = nullptr;
  QLabel* mBackendLabel = nullptr;
#ifdef MAKI_HAS_RCLCPP
  RosCppParameterBackend* mCppBackend = nullptr;
  bool mUseCpp = false;
#endif
};
}  // namespace maki
