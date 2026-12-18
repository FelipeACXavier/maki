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

  virtual Theme currentTheme() = 0;

  // GUI-thread only. IDs are local to the calling plugin.
  virtual void openView(const QString& id) = 0;
  virtual void updateView(const QString& id) = 0;

  // MAKI takes ownership and tracks the dialog until it is destroyed.
  // The same live dialog may be shown again. Keep a QPointer in the plugin.
  virtual void showDialog(QDialog* dialog) = 0;
};

}  // namespace maki
