#pragma once

#include <QPointer>
#include <functional>
#include <vector>

#include "plugin/iui.h"

class QWidget;

class PluginUIService final : public maki::IUI
{
public:
  // Host callbacks, NOT plugin callbacks. The manager resolves local view
  // IDs using the owner ID, so two plugins can both expose a "main" view.
  using ViewOperation = std::function<void(const QString& pluginId, const QString& viewId)>;
  using ThemeProvider = std::function<maki::Theme()>;

  PluginUIService(const QString& pluginId, QWidget& parentWindow, ViewOperation open, ViewOperation update, ThemeProvider theme);
  ~PluginUIService() override;

  void updateView(const QString& id) override;
  void openView(const QString& id) override;
  maki::Theme currentTheme() override;
  void showDialog(QDialog* dialog) override;

  // Called before destroying the plugin and unloading the library.
  void destroyDialogs();

private:
  QString mPluginId;
  QPointer<QWidget> mParentWindow;
  ViewOperation mOpen;
  ViewOperation mUpdate;
  ThemeProvider mTheme;
  std::vector<QPointer<QDialog>> mDialogs;
  bool mClosing = false;
};
