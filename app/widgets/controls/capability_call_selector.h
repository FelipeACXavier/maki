
#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>
#include <memory>

#include "control_widget.h"

class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QWheelEvent;
class QTextBrowser;

class StyledFrame;
class LibraryContainer;
class NodeSaveInfo;

namespace oclero::qlementine
{
class Label;
}

namespace maki
{
class SelectorWidget;
class ButtonWidget;
}  // namespace maki

class CapabilityCallSelector : public maki::ControlWidget
{
  Q_OBJECT

public:
  static CapabilityCallSelector* create(const QString& nodeId, QWidget* parent = nullptr);
  explicit CapabilityCallSelector(const QString& nodeId, QWidget* parent = nullptr);

  void start() override;
  void buildLibraries(const QVector<std::shared_ptr<NodeSaveInfo>>& nodes);

  maki::ButtonWidget* confirmButton() const;
  maki::SelectorWidget* eventSelector() const;

  void setTouring() override;

signals:
  void accepted(const QStringList& selected);
  void changedTabs(const int index);
  void eventSelected(const QString& eventName);

protected:
  void wheelEvent(QWheelEvent* event) override;

private:
  QStackedWidget* mStack = nullptr;
  StyledFrame* mContent = nullptr;

  oclero::qlementine::Label* mCapabilityLabel = nullptr;
  maki::SelectorWidget* mEventCombo = nullptr;
  maki::ButtonWidget* mConfirmButton = nullptr;

  std::shared_ptr<NodeSaveInfo> mSelectedCapability;
  const QString mNodeId;
  QTextBrowser* mEventInfo;

  void updateTab(const int tab);
  void selectCapability(const QString& instanceId, const QString& capabilityType);
  void confirmSelection();
  void showCapabilityPage();

  QString libraryFromId(const QString& id) const;
  LibraryContainer* getLibrary(const QString& id);
};
