#include "plugin_ui_service.h"

#include <QCoreApplication>
#include <QDialog>
#include <QThread>
#include <algorithm>
#include <utility>

namespace
{
void assertGuiThread()
{
  Q_ASSERT(QCoreApplication::instance());
  Q_ASSERT(QThread::currentThread() == QCoreApplication::instance()->thread());
}
}  // namespace

PluginUIService::PluginUIService(const QString& pluginId, QWidget& parentWindow,
                                 ViewOperation open, ViewOperation update, ThemeProvider theme)
    : mPluginId(pluginId.constData(), pluginId.size())
    , mParentWindow(&parentWindow)
    , mOpen(std::move(open))
    , mUpdate(std::move(update))
    , mTheme(std::move(theme))
{
}

PluginUIService::~PluginUIService()
{
  destroyDialogs();
}

void PluginUIService::updateView(const QString& id)
{
  assertGuiThread();
  if (!mClosing && mUpdate)
    mUpdate(mPluginId, QString(id.constData(), id.size()));
}

void PluginUIService::openView(const QString& id)
{
  assertGuiThread();
  if (!mClosing && mOpen)
    mOpen(mPluginId, QString(id.constData(), id.size()));
}

maki::Theme PluginUIService::currentTheme()
{
  assertGuiThread();
  return mTheme ? mTheme() : maki::Theme{};
}

void PluginUIService::showDialog(QDialog* dialog)
{
  assertGuiThread();
  if (!dialog)
    return;

  if (mClosing || !mParentWindow)
  {
    // Ownership would otherwise be ambiguous on rejected requests.
    delete dialog;
    return;
  }

  std::erase_if(mDialogs, [](const auto& item) { return item.isNull(); });
  if (std::none_of(mDialogs.begin(), mDialogs.end(),
                   [dialog](const auto& item) { return item.data() == dialog; }))
  {
    mDialogs.emplace_back(dialog);
  }

  dialog->setParent(mParentWindow.data(), dialog->windowFlags());
  dialog->show();
  dialog->raise();
  dialog->activateWindow();
}

void PluginUIService::destroyDialogs()
{
  assertGuiThread();
  mClosing = true;

  // Never use deleteLater here: the event could be processed after the
  // plugin's code has been unmapped. QPointer handles dialogs already closed.
  auto dialogs = std::move(mDialogs);
  mDialogs.clear();
  for (const auto& dialog : dialogs)
    if (dialog)
      delete dialog.data();
}
