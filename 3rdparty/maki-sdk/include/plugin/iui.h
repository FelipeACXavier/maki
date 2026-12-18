#pragma once
#include <QGraphicsScene>
#include <QIcon>
#include <QPalette>

#include "mission_parameter.h"
#include "result.h"
#include "theme.h"
#include "tool.h"

class QDialog;

namespace maki
{
class IUI
{
public:
  virtual ~IUI() = default;
  virtual void updateScene(const QString& name) = 0;
  virtual void openScene(const QString& name) = 0;
  virtual Theme currentTheme() = 0;
  virtual void registerPlugin(const QString& name, std::function<VoidResult(QGraphicsScene* scene)> callback) = 0;
  virtual void deregisterPlugin(const QString& name) = 0;
  virtual void registerTools(const QString& name, const QVector<Tool>& tool) = 0;
  virtual VoidResult registerMissionParameter(const maki::MissionParameter& parameter) = 0;
  virtual void showDialog(QDialog* dialog) = 0;

  virtual void addTab(const QString& name, QWidget* tabWidget) = 0;
  virtual void closeTab(const QString& name, QWidget* tabWidget) = 0;
};

}  // namespace maki
