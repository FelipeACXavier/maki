#pragma once

#include <QMap>
#include <QObject>
#include <QPointer>
#include <QVector>
#include <oclero/qlementine.hpp>

#include "plugin/theme.h"
#include "plugin/tool.h"
#include "plugin/view_contribution.h"

class QMenu;
class QWidget;

namespace maki
{
class EditorWorkspace;
}

// Host-side registry. Plugins only see IUI through their scoped host facade.
class PluginTab final : public QObject
{
  Q_OBJECT

public:
  PluginTab(QMenu* menu, QMenu* toolsMenu, maki::EditorWorkspace* workspace, QObject* parent = nullptr);
  ~PluginTab() override;

  VoidResult registerContributions(const QString& pluginId, const QString& name, const QVector<maki::plugin::ViewContribution>& views,
                                   const QVector<maki::plugin::Tool>& tools);
  VoidResult deregisterPlugin(const QString& pluginId);
  bool isDispatching() const;

  // Compatible with PluginUIService callbacks: owner + "/" + local ID.
  void openScene(const QString& key);
  void updateScene(const QString& key);
  maki::Theme currentTheme();
  void onThemeChanged();

private:
  struct Owner
  {
    QPointer<QMenu> viewsMenu;
    QPointer<QMenu> toolsMenu;
    QMap<QString, maki::plugin::ViewContribution> views;
    QMap<QString, maki::plugin::Tool> tools;
    // Keep even closed-but-deleteLater widgets until their QPointer clears.
    QVector<QPointer<QWidget>> widgets;
    bool retiring = false;
  };

  QPointer<QMenu> mMenu;
  QPointer<QMenu> mToolsMenu;
  QPointer<maki::EditorWorkspace> mWorkspace;
  QMap<QString, Owner> mOwners;
  int mDispatchDepth = 0;

  VoidResult openTool(const QString& owner, const QString& localId);
  void rememberWidget(Owner& owner, QWidget* widget);
  maki::Theme qlementineToMaki(const oclero::qlementine::Theme& theme) const;
};
