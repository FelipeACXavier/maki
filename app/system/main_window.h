#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QDir>
#include <QMainWindow>
#include <QStringLiteral>
#include <oclero/qlementine.hpp>

#include "focus_properties.h"
#include "json.h"
#include "main_window_layout.h"
#include "pipeline/pipeline_graph.h"
#include "result.h"
#include "widgets/notification_manager.h"
#include "widgets/settings_manager.h"

class Canvas;
class NodeItem;
class Pipeline;
class SaveInfo;
class SaveHandler;
class HostServices;
class PluginManager;
class SettingsManager;
class NotificationManager;
class PluginTab;
class PluginView;
class QPlainTextEdit;
class LanguageManager;
class EdgeRouter;
class DraggableItem;
class LibraryContainer;
class ITour;
class BreadcrumbWidget;
class DocumentService;
class PluginActionPalette;

struct DocumentEvent;
template <typename Event>
class EventDispatcher;

namespace maki
{
class PluginPipeline;
class TraceabilityService;
class IExecutionReceiver;
}  // namespace maki

/**
 * @brief The MainWindow class is the main window of the application.
 */
class MainWindow : public MainWindowLayout

{
  Q_OBJECT

public:
  /**
   * @brief Constructs a new MainWindow object.
   *
   * @param app Pointer to the QApplication instance.
   * @param themeManager Pointer to the ThemeManager instance.
   * @param parent Pointer to the parent widget, if any.
   */
  explicit MainWindow(QApplication* app, oclero::qlementine::ThemeManager* themeManager, QWidget* parent = nullptr);

  /**
   * @brief Destroys the MainWindow object.
   */
  ~MainWindow();

  /**
   * @brief Starts the application.
   *
   * @return VoidResult indicating success or failure.
   */
  VoidResult start();

private slots:
  /**
   * @brief Handles node selection events.
   *
   * @param node Pointer to the selected NodeItem.
   * @param selected True if the node is selected, false otherwise.
   */
  void onNodeSelected(const QString& nodeId, bool selected);

  /**
   * @brief Handles open flow events.
   *
   * @param flow Pointer to the opened Flow.
   * @param node Pointer to the associated NodeItem.
   */
  void onOpenFlow(std::shared_ptr<FlowSaveInfo> flow, const QString& nodeId, const maki::FocusProperties& properties);

  void onOpenVerificationProperty(std::shared_ptr<FlowSaveInfo> flow, const QString& nodeId, const maki::FocusProperties& properties);

  /**
   * @brief Handles change events.
   *
   * @param event Pointer to the QEvent object.
   */
  void changeEvent(QEvent* event) override;

private:
  bool mStarted;
  std::unique_ptr<SaveHandler> mSaveHandler;                           /// Handler for saving data.
  std::unique_ptr<PluginManager> mPluginManager;                       /// Manager for plugins.
  std::shared_ptr<SettingsManager> mSettingsManager;                   /// Settings manager shared pointer.
  std::shared_ptr<LanguageManager> mLanguageManager;                   /// Language manager shared pointer.
  std::shared_ptr<EventDispatcher<DocumentEvent>> mDocumentScheduler;  /// Language manager shared pointer.
  std::shared_ptr<maki::TraceabilityService> mTraceabilityService;
  std::shared_ptr<DocumentService> mDocumentService;

  Pipeline* mPipeline = nullptr;                        /// Pointer to the pipeline.
  HostServices* mHostServices = nullptr;                /// Pointer to the host services.
  Canvas* mActiveCanvas = nullptr;                      /// Pointer to the active canvas.
  PluginTab* mPluginTab = nullptr;                      /// Pointer to the plugin tab.
  NotificationManager* mNotificationManager = nullptr;  /// Pointer to the notification manager.
  maki::PluginPipeline* mPluginPipeline = nullptr;
  maki::IExecutionReceiver* mMonitoringServer = nullptr;
  PluginActionPalette* mPluginPalette = nullptr;

  oclero::qlementine::ThemeManager* mThemeManager;  /// Pointer to the theme manager.

  std::shared_ptr<EdgeRouter> mRouter;

  QApplication* mApp;  /// Pointer to the QApplication instance.

  friend class ITour;
  std::shared_ptr<ITour> mTourGuide;  /// Language manager shared pointer.

  /**
   * @brief Returns the active canvas.
   *
   * @return Canvas* Pointer to the active canvas.
   */
  Canvas* canvas() const;

  /**
   * @brief Returns the root canvas.
   *
   * @return Canvas* Pointer to the root canvas.
   */
  Canvas* rootCanvas() const;

  /**
   * @brief Loads elements into the application.
   *
   * @return VoidResult indicating success or failure.
   */
  VoidResult loadElements();

  /**
   * @brief Loads a library based on the provided configuration.
   *
   * @param config JSON object containing the library configuration.
   * @return VoidResult indicating success or failure.
   */
  VoidResult loadLibrary(const JSON& config, bool dataOnly);

  /**
   * @brief Loads an element library based on the provided name and configuration.
   *
   * @param name Name of the library to load.
   * @param config JSON object containing the library configuration.
   * @return VoidResult indicating success or failure.
   */
  VoidResult loadElementLibrary(const QString& name, const JSON& config, bool dataOnly);

  /**
   * @brief Binds signals and slots for the application.
   */
  void bind();

  /**
   * @brief Binds signals and slots for the canvas.
   */
  void bindCanvas(Canvas* canvas);

  /**
   * @brief Unbinds signals and slots for the canvas.
   */
  void unbindCanvas(Canvas* canvas);

  /**
   * @brief Binds shortcuts to actions.
   */
  void bindShortcuts();

  /**
   * @brief Starts the user interface.
   */
  void startUI();

  /**
   * @brief Handles changes in the canvas tab.
   *
   * @param index Index of the changed tab.
   */
  void onCanvasTabChanged(const QString& text, QWidget* widget);

  /**
   * @brief Closes a canvas tab at the specified index.
   *
   * @param index Index of the tab to close.
   */
  void closeCanvasTab(QWidget* widget);

  /**
   * @brief Converts a library type to its corresponding index.
   *
   * @param type Library type to convert.
   * @return int Index corresponding to the library type.
   */
  int libraryTypeToIndex(Types::LibraryTypes type) const;

  /**
   * @brief Handles theme change events.
   *
   * @param t Name of the new theme.
   * @param at List of theme information.
   */
  void onThemeChanged(const AppearanceSettings& themeName);

  /**
   * @brief Handles settings change events.
   */
  void onSettingsChanged();

  /**
   * @brief Shows the about dialog.
   */
  void showAboutDialog();

  /**
   * @brief Adds a browser tab to the application.
   */
  void addBrowserTab();

  /**
   * @brief Adds a plugin tab with the specified name and view.
   *
   * @param name Name of the plugin tab.
   * @param view Pointer to the PluginView instance.
   */
  void addPluginTab(const QString& name, PluginView* view);

  /**
   * @brief Removes a plugin tab with the specified name
   *
   * @param view Pointer to the PluginView instance to be removed;
   */
  void removePluginTab(PluginView* view);

  /**
   * @brief Adds an editor tab with the specified view.
   *
   * @param view Pointer to the QPlainTextEdit instance.
   */
  void addEditorTab(QPlainTextEdit* view);

  void focusOn(const QString& nodeId, const QString& flowId, const maki::FocusProperties& properties);
  Canvas* getCanvasWithId(const QString& canvasId) const;

  // ================================================
  // Actions
  void onActionNew(const QString& templatePath) override;                 /// Handles new action.
  void onActionLoad(const QString& filename, bool fromTemplate = false);  /// Handles load action with a specified file name.
  VoidResult onActionSave();                                              /// Handles save action.
  void onActionExit();                                                    /// Handles exit action.
  void onActionRestart();                                                 /// Handles restart action.
  void onActionSaveAs();                                                  /// Handles save as action.
  void onActionGenerate(const QString& pipelineId, bool fromScratch);     /// Handles generate action.
  void onActionDeletePipeline(const QString& pipelineId);                 /// Handles pipeline deletion.
  void onActionEditPipeline(const QString& pipelineId);                   /// Handles generate action.
  void onActionRenamePipeline(const QString& pipelineId);                 /// Handles generate action.
  void onActionLogLevelChanged();                                         /// Handles log level change action.
  void onFileLoaded(const QString& file, const SaveInfo& info, const QString& error, bool fromTemplate);
  VoidResult loadLastSession();

  void createFlow(const QString& ownerNodeId);
  void startFirstTour(bool onStartUp);
  void showTabForLibrary(const Types::LibraryTypes type);

  BreadcrumbWidget* breadcrumb() const;
};  // namespace qlementclassMainWindow:public MainWindowLayout

#endif  // MAINWINDOW_H
