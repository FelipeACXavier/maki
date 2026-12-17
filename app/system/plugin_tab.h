#pragma once

#include <QGraphicsView>
#include <oclero/qlementine.hpp>

#include "mission_parameter.h"
#include "plugin/iui.h"
#include "result.h"

namespace maki
{
class IUI;
}

class PluginView;

/**
 * @brief Tab manager responsible for integrating plugin-provided views into the UI.
 *
 * PluginTab allows external plugins to register graphical views that operate
 * on a QGraphicsScene. Each plugin registers a callback that populates a scene
 * when the tab is opened or updated. The class also integrates plugin entries
 * into the application menu and propagates theme changes to the plugin views.
 */
class PluginTab : public QObject, public maki::IUI
{
  Q_OBJECT
public:
  /**
   * @brief Constructs a PluginTab instance.
   *
   * @param menu Menu where plugin entries will be added.
   * @param parent Optional Qt parent object.
   */
  explicit PluginTab(QMenu* menu, QMenu* toolsMenu, QObject* parent = nullptr);

  /**
   * @brief Updates the scene associated with a plugin tab.
   *
   * This triggers the plugin callback responsible for populating
   * or refreshing the scene content.
   *
   * @param name Name of the plugin tab to update.
   */
  void updateScene(const QString& name) override;

  /**
   * @brief Opens the scene associated with a plugin tab.
   *
   * Emits a signal that allows the UI to display the corresponding
   * PluginView.
   *
   * @param name Name of the plugin tab to open.
   */
  void openScene(const QString& name) override;

  /**
   * @brief Returns the currently active theme variables.
   *
   * Plugins may use these variables to style their visual components
   * consistently with the rest of the application.
   *
   * @return The current theme variable set.
   */
  maki::Theme currentTheme() override;

  /**
   * @brief Registers a plugin-provided tab.
   *
   * The plugin provides a callback that receives a QGraphicsScene
   * and populates it with its visual content.
   *
   * @param name Name of the plugin tab.
   * @param callback Function responsible for populating the scene.
   */
  void registerPlugin(const QString& name, std::function<VoidResult(QGraphicsScene* scene)> callback) override;

  /**
   * @brief Deregisters a plugin.
   *
   * @param name Name of the plugin to be deregsitered.
   */
  void deregisterPlugin(const QString& name) override;

  void registerTools(const QString& name, const QVector<maki::Tool>& tool) override;

  VoidResult registerMissionParameter(const maki::MissionParameter& parameter) override;

  void showDialog(QDialog* dialog) override;

  /**
   * @brief Notifies the tab that the application theme has changed.
   *
   * This allows plugin views to update their styling according
   * to the new theme.
   */
  void onThemeChanged();

  void addTab(const QString& name, QWidget* tabWidget) override;
  void closeTab(const QString& name, QWidget* tabWidget) override;

signals:
  /**
   * @brief Signal emitted when a plugin view should be opened.
   *
   * The UI layer can connect to this signal to display the view
   * associated with the plugin.
   *
   * @param name Name of the plugin tab.
   * @param view Pointer to the PluginView instance.
   */
  void openView(const QString& name, PluginView* view);

  void openInternalToolRequested(const QString& id, const QIcon& icon, std::function<QWidget*(QWidget* parent)> create) const;

  /**
   * @brief Signal emitted when a plugin view should be closed.
   *
   * The UI layer can connect to this signal to close the view
   * associated with the plugin.
   *
   * @param view Pointer to the PluginView instance.
   */
  void closeView(PluginView* view);

  void addBottomTab(const QString& name, QWidget* tab);
  void removeBottomTab(QWidget* tab);

  void createMissionParameter(const maki::MissionParameter& parameter, VoidResult& result);

private:
  /**
   * @brief Internal data structure storing information about a plugin tab.
   */
  struct PluginData
  {
    /// Pointer to the graphical view associated with the plugin.
    PluginView* view;

    /// Scene used by the plugin to render its graphical content.
    QGraphicsScene* scene;

    /// Callback responsible for populating or updating the scene.
    std::function<VoidResult(QGraphicsScene* scene)> callback;

    /// QAction used to open this plugin
    QAction* action;

    QWidget* tab;
  };

  /// Menu where plugin tabs are registered as actions.
  QMenu* mMenu;

  /// Menu where toolsare registered as actions.
  QMenu* mToolsMenu;

  /// Mapping between plugin names and their associated data.
  QMap<QString, PluginData> mTabs;
  QMap<QString, maki::Tool> mTools;

  /**
   * @brief Converts a qlementine theme to the maki theme
   *
   * @param theme The qlemetine theme to be converted
   * @return A maki::Theme corresponding to the qlementine theme
   */
  maki::Theme qlementineToMaki(const oclero::qlementine::Theme& theme) const;

  VoidResult openTool(const QString& id) const;

  QAction* findToolSection(const QString& name) const;
};
