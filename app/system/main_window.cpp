#include "main_window.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDrag>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QListWidgetItem>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QString>
#include <QTextBlock>
#include <QTextBrowser>
#include <QUndoGroup>
#include <QUrl>
#include <QWidget>
#include <memory>
#include <oclero/qlementine/widgets/AboutDialog.hpp>
#include <oclero/qlementine/widgets/AbstractItemListWidget.hpp>

#include "app_configs.h"
#include "app_paths.h"
#include "canvas/behaviour_canvas.h"
#include "canvas/canvas.h"
#include "canvas/canvas_view.h"
#include "canvas/edge_router.h"
#include "canvas/elements/draggable.h"
#include "canvas/elements/flow.h"
#include "canvas/elements/node.h"
#include "canvas/pipeline_canvas.h"
#include "canvas/structure_canvas.h"
#include "canvas/verification_canvas.h"
#include "config.h"
#include "config_table.h"
#include "document/canvas_info.h"
#include "document/flow_info.h"
#include "document_service.h"
#include "host_services.h"
#include "keys.h"
#include "logging.h"
#include "macros.h"
#include "monitoring/tcp_execution_receiver.h"
#include "notifications.h"
#include "pipeline/pipeline.h"
#include "pipeline/pipeline_graph.h"
#include "pipeline/plugin_action_registry.h"
#include "pipeline/plugin_pipeline.h"
#include "plugin_action_palette.h"
#include "plugin_manager.h"
#include "plugin_tab.h"
#include "plugin_ui_service.h"
#include "plugin_view.h"
#include "process_log_bridge.h"
#include "result.h"
#include "save_handler.h"
#include "style_helpers.h"
#include "system/main_window_layout.h"
#include "traceability_service.h"
#include "tutorials/tours/first_tour.h"
#include "type_registry.h"
#include "types.h"
#include "widgets/controls/capability_call_selector.h"
#include "widgets/dialogs/prompt.h"
#include "widgets/dialogs/text_prompt.h"
#include "widgets/editor/editor_tab_group.h"
#include "widgets/editor/editor_workspace.h"
#include "widgets/language_manager.h"
#include "widgets/library_container.h"
#include "widgets/library_scene.h"
#include "widgets/log_table_widget.h"
#include "widgets/notification_manager.h"
#include "widgets/properties/mission_parameter_widget.h"
#include "widgets/properties/properties_menu.h"
#include "widgets/section.h"
#include "widgets/settings_dialog.h"
#include "widgets/settings_manager.h"
#include "widgets/structure/breadcrumb.h"
#include "widgets/structure/event_dialog.h"
#include "widgets/structure/file_menu.h"
#include "widgets/structure/system_menu.h"
#include "widgets/type_editor.h"

static QWidget* findAncestor(QWidget* w, const QMetaObject* type)
{
  while (w)
  {
    // LOG_TRACE("Finding: {} vs {}", type->className(), w->metaObject(->className()));
    if (w->metaObject()->inherits(type))
      return w;

    w = w->parentWidget();
  }
  return nullptr;
}

#define IN_TYPE(OBJ, TYPE) qobject_cast<TYPE*>(findAncestor(OBJ, &TYPE::staticMetaObject))

MainWindow::MainWindow(QApplication* app, oclero::qlementine::ThemeManager* themeManager, QWidget* parent)
    : MainWindowLayout(parent)
    , mStarted(false)
    , mActiveCanvas(nullptr)
    , mThemeManager(themeManager)
    , mApp(app)
{
}

MainWindow::~MainWindow()
{
  notification::gNotificationStream = nullptr;
  notification::gLongNotificationStream = nullptr;

  if (mNotificationManager)
  {
    delete mNotificationManager;
    mNotificationManager = nullptr;
  }
}

VoidResult MainWindow::start()
{
  logging::gSilentLog = false;
  logging::gMinLogLevel = logging::LogLevel::Debugging;
  logging::gSourceName = Config::APPLICATION_NAME.toStdString();
  logging::gLogToStream = [table = QPointer<LogTableWidget>(mLogTable)](std::chrono::system_clock::time_point ts, logging::LogLevel level,
                                                                        const std::string& source, const std::string& filename, const uint32_t& line,
                                                                        const std::string& message) {
    if (table)
      table->append(level, source, filename, line, message);
  };

  notification::gNotificationStream = [this](logging::LogLevel level, const std::string& header, const std::string& message) {
    if (mNotificationManager)
      mNotificationManager->showNotification(QString::fromStdString(header), QString::fromStdString(message), level);

    // Make sure every notification is also logged
    logging::Log(level, "Notification", 0, std::format("{}, {}", header, message));
  };
  notification::gLongNotificationStream = [this](const QString& id, logging::LogLevel level, const std::string& header, QWidget* body) {
    if (mNotificationManager)
      return mNotificationManager->showLongNotification(id, QString::fromStdString(header), body, level);
    return QString();
  };

  for (const auto& t : AppPaths::themes())
    mThemeManager->loadDirectory(t);

  LOG_DEBUG("Starting the main window");
  mDocumentScheduler = std::make_shared<EventDispatcher<DocumentEvent>>();
  SaveInfo::instance().setScheduler(mDocumentScheduler);

  LOG_INFO("Using application path: {}", QCoreApplication::applicationDirPath());
  mSaveHandler = std::make_unique<SaveHandler>(this);
  mSettingsManager = std::make_shared<SettingsManager>(mThemeManager, this);
  mLanguageManager = std::make_shared<LanguageManager>(this);
  mTraceabilityService = std::make_shared<maki::TraceabilityService>();
  mDocumentService = std::make_shared<DocumentService>(SaveInfo::instance(), *mMissionParameters);
  mRouter = std::make_shared<EdgeRouter>();

  // auto processPipeline = new Pipeline(this);
  mPipeline = new Pipeline(this);
  mPluginPipeline = new maki::PluginPipeline(this);
  mNotificationManager = new NotificationManager(mEditorWorkspace, this);

  // Plugin stuff
  mPluginTab = new PluginTab(mSpecialTabsMenu, mToolsMenu, mEditorWorkspace, this);
  mPluginPalette = new PluginActionPalette(*mPipelineTab, [this]() { return mSettingsManager->appearance().numberOfColumns; }, this);

  PluginManager::HostBindings bindings;
  bindings.createServices = [this](const maki::Manifest& manifest) -> std::unique_ptr<maki::IHostServices> {
    auto ui = std::make_unique<PluginUIService>(
      manifest.id, *this, [this](const QString& owner, const QString& id) { mPluginTab->openScene(owner + "/" + id); },
      [this](const QString& owner, const QString& id) { mPluginTab->updateScene(owner + "/" + id); }, [this]() { return mPluginTab->currentTheme(); });

    auto services = std::make_unique<HostServices>(manifest.id, manifest.name, QCoreApplication::applicationDirPath(), *mDocumentService, *mTraceabilityService,
                                                   std::move(ui), *mLogTable, *mNotificationManager);

    connect(services.get(), &HostServices::onFocusOnNode, this, &MainWindow::focusOn);
    return services;
  };
  bindings.releaseHostUi = [this](const QString& pluginId, maki::IHostServices& services) -> VoidResult {
    auto& host = static_cast<HostServices&>(services);

    host.beginUiShutdown();
    host.destroyDialogs();

    // Remove simulation controls from existing canvases.
    for (auto* editor : mEditorWorkspace->editors())
      if (auto* view = qobject_cast<CanvasView*>(editor))
      {
        if (auto* canvas = qobject_cast<Canvas*>(view->scene()))
          canvas->clearFocusImmediately();
      }

    host.destroySimulationControls();
    return VoidResult();
  };

  mPluginManager = std::make_unique<PluginManager>(*mPluginPipeline, *mPluginTab, *mPluginPalette, std::move(bindings));
  mMonitoringServer = new maki::TcpExecutionReceiver(5555, QHostAddress::LocalHost, this);

  mPluginTab = new PluginTab(mSpecialTabsMenu, mToolsMenu, mEditorWorkspace, this);

  mMissionParameters->documentUpdated();

  // mHostServices = new HostServices(this);
  // mHostServices->setTraceability(mTraceabilityService.get());

  new ProcessLogBridge(mPipeline, mLogTable, "Plugins", "plugin.install", "shared");

  startUI();
  bind();
  bindShortcuts();

  // Set initial tabs
  mPalette->setCurrentIndex(0);
  mNavigationTab->setCurrentIndex(0);
  mPropertiesTab->setCurrentIndex(0);

  // Load elements after the system started
  QTimer::singleShot(0, this, [this]() {
    if (mPluginManager && mSettingsManager)
      LOG_WARN_ON_FAILURE(mPluginManager->start());

    onSettingsChanged();

    LOG_WARN_ON_FAILURE(loadElements());
    auto loadedLastSession = VoidResult::Failed("Not restoring");
    if (mSettingsManager && mSettingsManager->general().restoreLastSession)
    {
      loadedLastSession = loadLastSession();
      LOG_WARN_ON_FAILURE(loadedLastSession);
    }

    // If we managed to restore the last session, then we don't need to load the template
    if (!loadedLastSession && !DEFAULT_TEMPLATE.isEmpty())
      onActionNew(DEFAULT_TEMPLATE);

    startFirstTour(true);

    // Only after all of this MAKI starts
    mStarted = true;
  });

  LOG_DEBUG("Main window started");

  return VoidResult();
}

void MainWindow::onThemeChanged(const AppearanceSettings& settings)
{
  // Apply the theme first so we can then call appStyle
  mThemeManager->setCurrentTheme(settings.theme);

  const auto* qlementineStyle = oclero::qlementine::appStyle();
  if (!qlementineStyle)
    return;

  const auto theme = qlementineStyle->theme();

  // These are used by the nodes
  Config::HIGHLIGHT = theme.primaryAlternativeColor;
  Config::HOVER = theme.primaryColor;
  Config::FOREGROUND = theme.secondaryColor;

  // Update the libraries
  for (const auto& section : mStructureTab->findChildren<SectionWidget*>())
    if (auto* library = qobject_cast<LibraryContainer*>(section->content()))
      qobject_cast<LibraryScene*>(library->scene())->themeChanged();

  // Update all items in all canvases
  for (auto* editor : mEditorWorkspace->editors())
    if (auto* view = qobject_cast<CanvasView*>(editor))
    {
      view->onSettingsChanged(settings);
      if (auto* scene = qobject_cast<Canvas*>(view->scene()))
      {
        scene->themeChanged();
        scene->settingsChanged(settings);
      }
    }

  if (mPluginTab)
    mPluginTab->onThemeChanged();

  LOG_DEBUG("BAR STATUS: {} vs {}, started: {}", mMenuBar->isNativeMenuBar(), settings.nativeMenuBar, mStarted);
  auto menuBarChanged = mMenuBar->isNativeMenuBar() != settings.nativeMenuBar;
  mMenuBar->setNativeMenuBar(settings.nativeMenuBar);
  if (mStarted && menuBarChanged)
  {
    if (maki::confirmationPrompt("A full restart is required for the menu bar to be updated", "Restart now", "Restart later"))
      onActionRestart();
  }
}

void MainWindow::onSettingsChanged()
{
  if (!mSettingsManager)
    return;

  LOG_DEBUG("Settings changed");

  onThemeChanged(mSettingsManager->appearance());

  if (mFileMenu)
    mFileMenu->setGenerationRoot(mSettingsManager->generation().generationDir);

  if (mLanguageManager)
    mLanguageManager->setLanguage(mSettingsManager->general().language);

  if (mSaveHandler)
    mSaveHandler->setLastDir(mSettingsManager->general().lastOpenFileDir);

  if (mNotificationManager)
    mNotificationManager->settingsChanged(mSettingsManager->general());

#ifdef TRACE_LOGS
  if (mSettingsManager->general().enableDebugLogs)
    logging::gMinLogLevel = logging::LogLevel::Trace;
  else
    logging::gMinLogLevel = logging::LogLevel::Debugging;
#else
  if (mSettingsManager->general().enableDebugLogs)
    logging::gMinLogLevel = logging::LogLevel::Debugging;
  else
    logging::gMinLogLevel = logging::LogLevel::Info;
#endif

  if (mLogTable)
  {
    mLogTable->onSettingsChanged(mSettingsManager->general());
    if (mSettingsManager->appearance().startLogFilterExpanded)
      mLogTable->showAll();
  }

  if (mInfoText && !mSettingsManager->general().showWelcomeMessage)
    mInfoText->clear();

  if (mRouter)
    mRouter->setRouteOption((EdgeRouter::Option)mSettingsManager->appearance().edgeShape);

  // Update node palette
  for (const auto& section : mPalette->findChildren<SectionWidget*>())
    if (auto* library = qobject_cast<LibraryContainer*>(section->content()))
      library->setColumnCount(mSettingsManager->appearance().numberOfColumns);
}

void MainWindow::startUI()
{
  CanvasView* canvasView = new CanvasView(mEditorWorkspace);
  StructureCanvas* structureCanvas = new StructureCanvas(Config::MAIN_CANVAS, mRouter, canvasView);
  bindCanvas(structureCanvas);

  mActiveCanvas = structureCanvas;
  canvasView->setScene(structureCanvas);

  // Add the editor to the canvas and make sure it is active
  BreadcrumbWidget::createForEditor(canvasView, SaveInfo::instance().name);
  mEditorWorkspace->addEditor(Config::MAIN_CANVAS, canvasView, tr("System"), QIcon(":/icons/structure.svg"), false);

  mUndoGroup->addStack(structureCanvas->undoStack());
  mUndoGroup->setActiveStack(structureCanvas->undoStack());

  // Start all the different menus
  mPropertiesMenu->start();
  mPropertiesMenu->setUndoStack(structureCanvas->undoStack());
  mSystemMenu->start();
  mPipelineRun->start();

  showTabForLibrary(structureCanvas->type());
}

void MainWindow::bind()
{
  LOG_DEBUG("Binding UI callbacks");

  // General actions =============================================================
  auto* findAction = new QAction(tr("Find"), this);
  findAction->setShortcut(QKeySequence::Find);
  findAction->setShortcutContext(Qt::ApplicationShortcut);
  addAction(findAction);

  connect(findAction, &QAction::triggered, this, [this] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_TRACE("Focused on: {}", fw->metaObject()->className());
    // 1) If focus is in the node library panel -> search there
    if (auto* lib = IN_TYPE(fw, QTabWidget); lib == mPalette)
    {
      // For now, we only search in the structure tab
      mPaletteSearch->show();
      mPaletteSearch->widget()->setFocus(Qt::ShortcutFocusReason);
      return;
    }
    else if (auto* search = IN_TYPE(fw, maki::SearchWidget); search == mPaletteSearch)
    {
      mPaletteSearch->show();
      mPaletteSearch->widget()->setFocus(Qt::ShortcutFocusReason);
      return;
    }
    // 2) If focus is in the canvas -> search there
    else if (auto* view = IN_TYPE(fw, CanvasView))
    {
      Q_UNUSED(view);
      return;
    }
    else if (auto* bottom = IN_TYPE(fw, QStackedWidget); bottom == mBottomPanel)
    {
      if (mBottomPanel->currentIndex() == LOG_TAB_INDEX)
        mLogTable->search();
      return;
    }
  });

  // File actions =============================================================
  connect(mActionNew, &QAction::triggered, this, [this] { onActionNew(""); });
  mActionNew->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_N));

  connect(mActionOpen, &QAction::triggered, [this] { onActionLoad(""); });
  mActionOpen->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_O));

  connect(mActionSave, &QAction::triggered, [this] { LOG_WARN_ON_FAILURE(onActionSave()); });
  mActionSave->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_S));

  connect(mActionExit, &QAction::triggered, this, &MainWindow::onActionExit);

  connect(mActionSaveAs, &QAction::triggered, this, &MainWindow::onActionSaveAs);
  mActionSaveAs->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));

  connect(mPipelineRun, &ExecuteButton::executeRequested, this, &MainWindow::onActionGenerate);
  connect(mPipelineRun, &ExecuteButton::editOptionRequested, this, &MainWindow::onActionEditPipeline);
  connect(mPipelineRun, &ExecuteButton::renameOptionRequested, this, &MainWindow::onActionRenamePipeline);
  connect(mPipelineRun, &ExecuteButton::deleteOptionRequested, this, &MainWindow::onActionDeletePipeline);

  connect(mActionOpenRecent, &QMenu::aboutToShow, this, [this] {
    mActionOpenRecent->clear();

    const auto recentFiles = mSettingsManager->general().recentFiles;

    for (const auto& file : recentFiles)
    {
      auto text = elideLeft(file, mActionOpenRecent);
      text.replace("&", "&&");

      auto* action = mActionOpenRecent->addAction(text);
      action->setToolTip(file);
      connect(action, &QAction::triggered, this, [this, file] { onActionLoad(file); });
    }
  });  // View actions =============================================================
  mOpenComponentsPanel->setShortcut(QKeySequence(Qt::Key_F7));
  mOpenInfoPanel->setShortcut(QKeySequence(Qt::Key_F8));
  mOpenPropertiesPanel->setShortcut(QKeySequence(Qt::Key_F9));

  // connect(mPluginTab, &PluginTab::openInternalToolRequested, this,
  //         [this](const QString& id, const QIcon& icon, std::function<QWidget*(QWidget * parent)> create) {
  //           if (!mEditorWorkspace || !create)
  //             return;

  //           auto* toolView = create(mEditorWorkspace);
  //           mEditorWorkspace->addEditor(id, toolView, id, icon, true, true);
  //           mEditorWorkspace->activateEditor(id);
  //         });
  // connect(mPluginTab, &PluginTab::openView, this, &MainWindow::addPluginTab);
  // connect(mPluginTab, &PluginTab::closeView, this, &MainWindow::removePluginTab);
  // connect(mPluginTab, &PluginTab::createMissionParameter, this, [this](const maki::MissionParameter& parameter, VoidResult& result) {
  //   if (mMissionParameters)
  //     result = mMissionParameters->addParameter(parameter);
  // });

  mActionToggleToasts->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M));
  connect(mActionToggleToasts, &QAction::toggled, this, [this](bool toggled) {
    if (mNotificationManager)
      mNotificationManager->toggleMinimize(toggled);
  });

  // Diagram actions =============================================================
  connect(mActionAutoRoute, &QAction::triggered, this, [this] {
    if (canvas())
      canvas()->autoRoute();
  });
  mActionAutoRoute->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
  connect(mActionDistribute, &QAction::triggered, this, [this] {
    if (canvas())
      canvas()->requestDistributeNodes();
  });
  mActionDistribute->setShortcut(QKeySequence(Qt::ALT | Qt::Key_D));
  connect(mActionAlignH, &QAction::triggered, this, [this] {
    if (canvas())
      canvas()->alignSelectedNodes(Types::AlignmentMode::HORIZONTAL);
  });
  mActionAlignH->setShortcut(QKeySequence(Qt::ALT | Qt::Key_H));
  connect(mActionAlignV, &QAction::triggered, this, [this] {
    if (canvas())
      canvas()->alignSelectedNodes(Types::AlignmentMode::VERTICAL);
  });
  mActionAlignV->setShortcut(QKeySequence(Qt::ALT | Qt::Key_V));

  // Setting actions =============================================================
  connect(mOpenAllSettings, &QAction::triggered, this, [this] {
    if (!mPluginManager)
      return;
    if (mPluginPipeline && mPluginPipeline->isRunning())
    {
      NOTIFY_WARNING("Settings", "Finish the current generation pipeline before editing plugin settings.");
      return;
    }
    auto* settingsDialog = new SettingsDialog(tr("Settings"), mSettingsManager, mLanguageManager, mPluginManager->pluginSettings(),
                                              mPluginManager->pluginStatus(), this);
    settingsDialog->setAttribute(Qt::WA_DeleteOnClose);
    settingsDialog->setWindowModality(Qt::WindowModal);
    connect(settingsDialog, &SettingsDialog::pluginSettingsSaved, mPluginManager.get(), &PluginManager::applyPluginSettings);
    settingsDialog->show();
  });
  mOpenAllSettings->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Comma));

  connect(mActionDocumentation, &QAction::triggered, this, [] {
    if (maki::warningPrompt(tr("Going outside %1").arg(Config::APPLICATION_NAME), tr("This will open the documentation on your default browser. Continue?")))
      if (!QDesktopServices::openUrl(QUrl(Config::MAKI_WEBSITE)))
        NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "Could not open the documentation");
  });
  mActionDocumentation->setShortcut(QKeySequence(Qt::Key_F1));

  connect(mActionQuickStartGuide, &QAction::triggered, this, [this] {
    if (!SaveInfo::instance().getnodes().isEmpty())
    {
      NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "Make sure you are on an empty project before starting the Quick Start Guide");
      return;
    }

    startFirstTour(false);
  });
  connect(mAboutAction, &QAction::triggered, this, &MainWindow::showAboutDialog);
  mAboutAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F1));

  // Internal actions =============================================================
  connect(mEditorWorkspace, &maki::EditorWorkspace::activeEditorChanged, this, &MainWindow::onCanvasTabChanged);
  connect(mEditorWorkspace, &maki::EditorWorkspace::editorCloseRequested, this, &MainWindow::closeCanvasTab);

  connect(rootCanvas(), &Canvas::openFlow, this, &MainWindow::onOpenFlow);

  connect(mPropertiesMenu, &PropertiesMenu::flowSelected, this,
          [this](const QString& flowId, const QString& nodeId) { focusOn(nodeId, flowId, maki::FocusProperties::internal()); });
  connect(mPropertiesMenu, &PropertiesMenu::flowCreationRequested, this, &MainWindow::createFlow);
  // connect(mHostServices, &HostServices::onFocusOnNode, this, &MainWindow::focusOn);

  connect(mSystemMenu, &SystemMenu::editPipeline, this, &MainWindow::onActionEditPipeline);
  connect(mSystemMenu, &SystemMenu::removePipeline, this, &MainWindow::onActionDeletePipeline);
  connect(mSystemMenu, &SystemMenu::flowSelected, this,
          [this](const QString& flowId, const QString& nodeId) { focusOn(nodeId, flowId, maki::FocusProperties::internal()); });
  connect(mSystemMenu, &SystemMenu::nodeRemoved, rootCanvas(), &Canvas::onRemoveNode);
  connect(mSystemMenu, &SystemMenu::nodeFocused, this,
          [this](const QString& flowId, const QString& nodeId) { focusOn(nodeId, flowId, maki::FocusProperties::internal()); });

  connect(mPropertiesMenu, &PropertiesMenu::openParameter, this, [this](const QString& parameterId) {
    if (mBottomNavigation)
      mBottomNavigation->setCurrentIndex(MISSION_PARAMETER_INDEX);

    if (mMissionParameters)
      mMissionParameters->editParameter(parameterId);
  });

  connect(mTypeEditor, &maki::TypeEditor::requestFocus, this, [this] {
    if (mBottomNavigation)
      mBottomNavigation->setCurrentIndex(TYPE_EDITOR_INDEX);
  });

  connect(mInfoText, &QTextBrowser::anchorClicked, this, [](const QUrl& url) { maki::TypeRegistry::instance().showDefinition(typeFromLink(url)); });

  connect(mFileMenu, &GeneratedFilesPanel::openExternallyRequested, this, &MainWindow::addEditorTab);

  connect(mSaveHandler.get(), &SaveHandler::fileLoaded, this, &MainWindow::onFileLoaded);
  connect(mSaveHandler.get(), &SaveHandler::fileSaved, mSettingsManager.get(), &SettingsManager::addRecentFile);

  // connect(mPluginManager.get(), &PluginManager::pluginAdded, [this](const PluginManager::Plugin& plugin) {
  //   LOG_INFO("====== Plugin added ======");
  //   const auto& pplugin = plugin.plugin;

  //   QJsonObject library;
  //   library[ConfigKeys::NAME] = pplugin->languageName();
  //   library[ConfigKeys::TYPE] = ConfigKeys::PIPELINE;

  //   QJsonArray nodes;
  //   for (const auto& action : pplugin->pipelineActions())
  //   {
  //     LOG_DEBUG("Registering action: {}", action->id());
  //     LOG_WARN_ON_FAILURE(maki::PipelineActionRegistry::instance().registerAction(pplugin->languageName(), action));

  //     QJsonObject node;
  //     node[ConfigKeys::TYPE] = action->id();

  //     QJsonObject body;
  //     body[ConfigKeys::SHAPE] = "ellipse";
  //     body[ConfigKeys::TEXT_COLOR] = "#FFFFFF";
  //     body[ConfigKeys::BACKGROUND_COLOR] = "#D1D1D1";
  //     body[ConfigKeys::WIDTH] = 100;
  //     body[ConfigKeys::HEIGHT] = 100;
  //     body[ConfigKeys::ICON] = pplugin->manifest().iconPath;

  //     node[ConfigKeys::BODY] = body;

  //     QJsonArray ports = {"in", "out"};
  //     node[ConfigKeys::PORTS] = ports;

  //     QJsonArray properties;
  //     QJsonObject name;
  //     QJsonObject nameDefault;
  //     name[ConfigKeys::ID] = "name";
  //     name[ConfigKeys::TYPE] = "string";
  //     nameDefault[ConfigKeys::KIND] = "string";
  //     nameDefault[ConfigKeys::VALUE] = action->displayName();
  //     name[ConfigKeys::DEFAULT] = nameDefault;
  //     properties.append(name);

  //     for (const auto& p : action->parameters())
  //     {
  //       QJsonObject prop;
  //       prop[ConfigKeys::ID] = p.getid();
  //       prop[ConfigKeys::TYPE] = QString::fromStdString(p.gettype().toString());
  //       if (const auto* val = maki::asValue(p.getvalue()))
  //         name[ConfigKeys::DEFAULT] = val->toJson();
  //       properties.append(prop);
  //     }

  //     node[ConfigKeys::PROPERTIES] = properties;
  //     nodes.append(node);
  //   }

  //   library[ConfigKeys::NODES] = nodes;
  //   LOG_WARN_ON_FAILURE(loadElementLibrary(library[ConfigKeys::NAME].toString(), library, false));
  // });
  connect(mSettingsManager.get(), &SettingsManager::settingsChanged, this, &MainWindow::onSettingsChanged);

  // Pipeline stuff =============================================================
  connect(mPluginPipeline, &maki::PluginPipeline::focusNodeRequested, this,
          [this](const QString& nodeId) { focusOn(nodeId, {}, maki::FocusProperties::internal()); });
  connect(mPluginPipeline, &maki::PluginPipeline::runnerPipelineCreated, this, [this](const QString& actionId, const QString& nodeId, Pipeline* runner) {
    if (!runner || !mLogTable)
      return;

    QString source = actionId.section('.', 0, 0);
    if (source.isEmpty())
      source = "Pipeline";
    else
      source[0] = source[0].toUpper();

    new ProcessLogBridge(runner, mLogTable, source, actionId, nodeId);
  });
  connect(mPluginPipeline, &maki::PluginPipeline::pipelineStarted, this, [this] {
    if (mMonitoringServer)
      mMonitoringServer->start();

    toggleGenerationButton(true);
  });
  connect(mPluginPipeline, &maki::PluginPipeline::pipelineFinished, this, [this](const QString& outputFolder) {
    if (!outputFolder.isEmpty())
      mFileMenu->setGenerationRoot(outputFolder);

    if (mMonitoringServer)
      mMonitoringServer->stop();

    for (const auto& editor : mEditorWorkspace->editors())
    {
      if (!editor)
        continue;

      if (auto* view = qobject_cast<CanvasView*>(editor); view)
        if (auto* canvas = qobject_cast<Canvas*>(view->scene()); canvas)
          canvas->clearFocus();
    }

    toggleGenerationButton(false);
  });

  // Search stuff =============================================================
  connect(mPaletteSearch, &maki::SearchWidget::valueChanged, this, [this](const QString& query) {
    // This is inefficient and might cause some issues in the future since the search is done on every input change.
    // Still, it is enough for now
    QList<SectionWidget*> sections = mStructureTab->findChildren<SectionWidget*>();
    for (const auto& section : sections)
      if (auto* library = qobject_cast<LibraryContainer*>(section->content()))
        section->setExpanded(library->filterNodes(query) || query.isEmpty());
  });
  connect(mLogTable, &LogTableWidget::nodeIdClicked, this, [this](const QString& nodeId) { focusOn(nodeId, {}, maki::FocusProperties::internal()); });

  connect(mMonitoringServer, &maki::IExecutionReceiver::eventReceived, this, [this](const maki::ExecutionEvent& event) {
    LOG_INFO("Execution event, domain: {} artifact: {} kind: {} id: {} type: {}", event.domain, event.artifactId, event.kind, event.id,
             maki::toString(event.state));

    if (!mTraceabilityService)
      return;

    // Do not focus if we are currently focusing on an external editor
    if (mEditorWorkspace && mEditorWorkspace->isCurrentEditorExternal())
      return;

    const auto elements = mTraceabilityService->resolveToMaki({event.domain, event.artifactId, event.kind, event.id});
    for (const auto& element : elements)
    {
      LOG_INFO("Found match, node: {} flow: {} document: {}", element.id, element.flowId, element.documentId);
      focusOn(QString::fromStdString(element.id), QString::fromStdString(element.flowId),
              event.state == maki::ExecutionState::Started ? maki::FocusProperties::fromInfoMessage(QString("%1").arg(event.id))
                                                           : maki::FocusProperties::clear());
      break;
    }
  });
  connect(mMonitoringServer, &maki::IExecutionReceiver::errorOccurred, this, [](const QString& message) { LOG_WARNING("Execution receiver: {}", message); });
}

void MainWindow::changeEvent(QEvent* event)
{
  QMainWindow::changeEvent(event);
  if (event->type() == QEvent::LanguageChange)
  {
    LOG_DEBUG("Language changed");
    onLanguageChanged();
  }
}

void MainWindow::bindCanvas(Canvas* canvas)
{
  connect(canvas, &Canvas::openFlow, this, &MainWindow::onOpenFlow);
  connect(canvas, &Canvas::nodeSelected, this, &MainWindow::onNodeSelected);
  connect(canvas, &Canvas::focusOn, this, &MainWindow::focusOn);
  connect(canvas, &Canvas::createEvent, this, &MainWindow::createFlow);
  connect(canvas, &Canvas::flowRemoved, this, [this](const QString& flowId, const QString& ownerNodeId) {
    const QString tabId = QString::fromStdString(std::format("{}_{}", flowId, ownerNodeId));
    if (mEditorWorkspace)
      mEditorWorkspace->closeEditor(tabId);
  });
  connect(
    canvas, &Canvas::createVerificationProperty, this,
    [this](const QString& nodeId) {
      auto node = SaveInfo::instance().getNodeWithId(nodeId);
      if (!node)
        return;

      const auto name = maki::textPrompt(tr("Property name"), tr("Choose a property name"), this);
      if (name.isEmpty())
      {
        NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "{}", tr("No name provided"));
        return;
      }

      // Resolve the node again after the modal dialog.
      node = SaveInfo::instance().getNodeWithId(nodeId);
      if (!node)
        return;

      const auto exists = maki::anyOf(node->getverificationproperties(), [&name](const auto& opt) { return opt->getname() == name; });
      if (exists)
      {
        NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "{}: {}", tr("There is already a property named"), name);
        return;
      }

      auto info = std::make_shared<FlowSaveInfo>();
      info->setName(name);

      SaveInfo::instance().addVerificationPropertyToNode(nodeId, info, true);
      onOpenVerificationProperty(info, nodeId, maki::FocusProperties::internal());
    },
    Qt::QueuedConnection);
  connect(canvas, &Canvas::transitionSelected, mPropertiesMenu, &PropertiesMenu::onTransitionSelected);
}

void MainWindow::unbindCanvas(Canvas* canvas)
{
  disconnect(canvas, &Canvas::openFlow, this, &MainWindow::onOpenFlow);
  disconnect(canvas, &Canvas::nodeSelected, this, &MainWindow::onNodeSelected);
  disconnect(canvas, &Canvas::focusOn, this, &MainWindow::focusOn);
  disconnect(canvas, &Canvas::createEvent, this, &MainWindow::createFlow);
  disconnect(canvas, &Canvas::transitionSelected, mPropertiesMenu, &PropertiesMenu::onTransitionSelected);
}

void MainWindow::bindShortcuts()
{
  // Copy
  new QShortcut(QKeySequence::Copy, this, [] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_DEBUG("Copy, focused on: {}", fw->metaObject()->className());
    if (auto* textEdit = IN_TYPE(fw, QTextEdit))
    {
      textEdit->copy();
    }
    else if (auto* canvasView = IN_TYPE(fw, CanvasView))
    {
      if (auto* scene = qobject_cast<Canvas*>(canvasView->scene()))
        scene->copySelectedItems(nullptr);
    }
    else if (auto* lineEdit = IN_TYPE(fw, QLineEdit))
    {
      lineEdit->copy();
    }
    else if (auto* textEdit = IN_TYPE(fw, QPlainTextEdit))
    {
      textEdit->copy();
    }
  });
  // Paste
  new QShortcut(QKeySequence::Paste, this, [] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_DEBUG("Paste, focused on: {}", fw->metaObject()->className());
    // 1) If focus is in the node library panel -> search there
    if (auto* textEdit = IN_TYPE(fw, QTextEdit))
    {
      if (!textEdit->isReadOnly())
        textEdit->paste();

      return;
    }
    else if (auto* canvasView = IN_TYPE(fw, CanvasView))
    {
      if (auto* scene = qobject_cast<Canvas*>(canvasView->scene()))
        scene->pasteCopiedItems();

      return;
    }
    else if (auto* lineEdit = IN_TYPE(fw, QLineEdit))
    {
      lineEdit->paste();
    }
  });
  new QShortcut(QKeySequence(Qt::Key_F2), this, [] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_DEBUG("Rename, focused on: {}", fw->metaObject()->className());
    if (auto* canvasView = IN_TYPE(fw, CanvasView))
    {
      if (auto* scene = qobject_cast<Canvas*>(canvasView->scene()); !scene->selectedItems().isEmpty())
        scene->renameSelectedNode();
    }
  });
  // Focus shift backward
  new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), this, [this] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_TRACE("Ctrl, tab, focused on: {}", fw->metaObject()->className());
    if (auto* stackedWidget = IN_TYPE(fw, QStackedWidget); stackedWidget == mBottomPanel && mBottomNavigation)
    {
      int next = mBottomNavigation->currentIndex() - 1;
      mBottomNavigation->setCurrentIndex(next < 0 ? mBottomNavigation->itemCount() - 1 : next);
      return;
    }
    else if (auto* widget = IN_TYPE(fw, oclero::qlementine::AbstractItemListWidget); widget == mBottomNavigation)
    {
      int next = mBottomNavigation->currentIndex() - 1;
      mBottomNavigation->setCurrentIndex(next < 0 ? mBottomNavigation->itemCount() - 1 : next);
      return;
    }
    else if (auto* tabWidget = IN_TYPE(fw, maki::EditorWorkspace); tabWidget == mEditorWorkspace)
    {
      auto* group = mEditorWorkspace->activeGroup();
      if (!group)
        return;

      int next = group->currentIndex() - 1;
      group->setCurrentIndex(next < 0 ? group->count() - 1 : next);
      return;
    }
  });
  // Focus shift forward
  new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab), this, [this] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_TRACE("Ctrl, shift, tab, focused on: {}", fw->metaObject()->className());
    if (auto* stackedWidget = IN_TYPE(fw, QStackedWidget); stackedWidget == mBottomPanel && mBottomNavigation)
    {
      int next = mBottomNavigation->currentIndex() + 1;
      mBottomNavigation->setCurrentIndex(next >= mBottomNavigation->itemCount() ? 0 : next);
      return;
    }
    else if (auto* widget = IN_TYPE(fw, oclero::qlementine::AbstractItemListWidget); widget == mBottomNavigation)
    {
      int next = mBottomNavigation->currentIndex() + 1;
      mBottomNavigation->setCurrentIndex(next >= mBottomNavigation->itemCount() ? 0 : next);
      return;
    }
    else if (auto* tabWidget = IN_TYPE(fw, maki::EditorWorkspace); tabWidget == mEditorWorkspace)
    {
      auto* group = mEditorWorkspace->activeGroup();
      if (!group)
        return;

      int next = group->currentIndex() + 1;
      group->setCurrentIndex(next >= group->count() ? 0 : next);
      return;
    }
  });
  // Center nodes
  new QShortcut(QKeySequence(Qt::ALT | Qt::Key_C), this, [this] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_TRACE("ALT+C, focused on: {}", fw->metaObject()->className());
    if (auto* tabWidget = IN_TYPE(fw, maki::EditorWorkspace); tabWidget == mEditorWorkspace)
    {
      if (auto* view = qobject_cast<CanvasView*>(mEditorWorkspace->activeEditor()); view)
        qobject_cast<Canvas*>(view->scene())->centerOnNodes();
    }
  });
  // Select all
  new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_A), this, [this] {
    QWidget* fw = QApplication::focusWidget();
    if (!fw)
      return;

    LOG_TRACE("CTRL+A, focused on: {}", fw->metaObject()->className());
    if (auto* tabWidget = IN_TYPE(fw, maki::EditorWorkspace); tabWidget == mEditorWorkspace)
    {
      if (auto* view = qobject_cast<CanvasView*>(mEditorWorkspace->activeEditor()); view)
        qobject_cast<Canvas*>(view->scene())->selectAll();
    }
  });
  // Delete
  new QShortcut(QKeySequence(Qt::Key_Delete), this, [this] {
    if (canvas())
      canvas()->deleteSelectedItems();
  });
  // Reload plugins
  new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::ALT | Qt::Key_R), this, [this] {
    if (mPluginManager && mPluginManager->currentPlugin())
      LOG_WARN_ON_FAILURE(mPluginManager->reloadPlugin(mPluginManager->currentPlugin()->languageName(), mHostServices));
  });
  // Add new mission parameter
  new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_P), this, [this] {
    if (mBottomNavigation)
      mBottomNavigation->setCurrentIndex(MISSION_PARAMETER_INDEX);

    if (mMissionParameters)
      mMissionParameters->addParameter();
  });
  // Add new record type
  new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_R), this, [this] {
    if (mBottomNavigation)
      mBottomNavigation->setCurrentIndex(TYPE_EDITOR_INDEX);

    if (mTypeEditor)
    {
      mTypeEditor->createRecord();
      mTypeEditor->focusCurrentEditor();
    }
  });
  // Add new alias type
  new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A), this, [this] {
    if (mBottomNavigation)
      mBottomNavigation->setCurrentIndex(TYPE_EDITOR_INDEX);

    if (mTypeEditor)
    {
      mTypeEditor->createAlias();
      mTypeEditor->focusCurrentEditor();
    }
  });
  // Add new enum type
  new QShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E), this, [this] {
    if (mBottomNavigation)
      mBottomNavigation->setCurrentIndex(TYPE_EDITOR_INDEX);

    if (mTypeEditor)
    {
      mTypeEditor->createEnum();
      mTypeEditor->focusCurrentEditor();
    }
  });

  mActionUndo->setShortcuts(QKeySequence::Undo);
  mActionRedo->setShortcuts(QKeySequence::Redo);
}

Canvas* MainWindow::canvas() const
{
  return mActiveCanvas;
}

Canvas* MainWindow::rootCanvas() const
{
  auto* view = qobject_cast<CanvasView*>(mEditorWorkspace->findEditor(Config::MAIN_CANVAS));
  if (!view)
    return nullptr;

  return qobject_cast<Canvas*>(view->scene());
}

VoidResult MainWindow::loadElements()
{
  LOG_DEBUG("Loading the elements");

  auto libPaths = AppPaths::libraries();
  auto loadLib = [this](const QStringList& libPaths, bool dataOnly) {
    for (const auto& path : libPaths)
    {
      QDir libDir(path);
      QStringList files = libDir.entryList(QDir::Files);
      for (const auto& file : files)
      {
        const auto fileName = libDir.absoluteFilePath(file);
        auto libRead = JSON::fromFile(fileName);
        if (!libRead.IsSuccess())
          return VoidResult::Failed("Failed to open library: {}", fileName);

        LOG_DEBUG("Trying to load library: {}", fileName);
        auto libConfig = libRead.Value();
        LOG_ERROR_ON_FAILURE(loadLibrary(libConfig, dataOnly));
      }
    }
    return VoidResult();
  };

  // First load all the available data types
  RETURN_ON_FAILURE(loadLib(libPaths, true));
  // Then the rest of the libraries
  RETURN_ON_FAILURE(loadLib(libPaths, false));

  // Once we are done with the libraries, we can make sure they are positioned on the top
  dynamic_cast<QVBoxLayout*>(mStructureTab->layout())->addStretch();
  dynamic_cast<QVBoxLayout*>(mBehaviourTab->layout())->addStretch();
  dynamic_cast<QVBoxLayout*>(mPipelineTab->layout())->addStretch();
  dynamic_cast<QVBoxLayout*>(mVerificationTab->layout())->addStretch();

  NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), "Loaded all libraries");
  return VoidResult();
}

VoidResult MainWindow::loadLibrary(const JSON& config, bool dataOnly)
{
  if (!config.contains(ConfigKeys::NAME))
    return VoidResult::Failed("Packages must have a name");

  if (!config.contains(ConfigKeys::LIBRARIES))
    return VoidResult::Failed("Packages must have libraries");

  QString name = config[ConfigKeys::NAME].toString();
  auto libraries = config[ConfigKeys::LIBRARIES].toArray();
  for (const auto& value : libraries)
  {
    if (!value.isObject())
      return VoidResult::Failed("Invalid library format");

    QJsonObject library = value.toObject();
    LOG_ERROR_ON_FAILURE(loadElementLibrary(name, library, dataOnly));
  }

  return VoidResult();
}

VoidResult MainWindow::loadElementLibrary(const QString& name, const JSON& config, bool dataOnly)
{
  if (!config.contains(ConfigKeys::TYPE))
    return VoidResult::Failed("Libraries must have a type");

  QString libraryName = config.contains(ConfigKeys::NAME) ? config[ConfigKeys::NAME].toString() : name;
  QString type = config[ConfigKeys::TYPE].toString();

  if (dataOnly && type == ConfigKeys::DATA)
    return maki::TypeRegistry::instance().loadFromLibrary(config);

  if (dataOnly || type == ConfigKeys::DATA)
    return VoidResult();

  LOG_DEBUG("Loading library: {} of {}", libraryName, name);

  // Every library is added to a new item in the toolbox.
  // We load those dynamically on startup.
  QWidget* toolbox = nullptr;
  if (type == ConfigKeys::STRUCTURAL)
    toolbox = mStructureTab;
  else if (type == ConfigKeys::BEHAVIOURAL)
    toolbox = mBehaviourTab;
  else if (type == ConfigKeys::PIPELINE)
    toolbox = mPipelineTab;
  else if (type == ConfigKeys::VERIFICATION)
    toolbox = mVerificationTab;
  else
    return VoidResult::Failed("Unknown library type: {}", type);

  LibraryContainer* sidebarview = LibraryContainer::create(libraryName, true, toolbox);
  const auto* sidebarScene = dynamic_cast<LibraryScene*>(sidebarview->scene());
  connect(sidebarScene, &LibraryScene::libraryNodeSelected, [this](const QString& nodeType, const QString& /* instanceId */) {
    if (auto info = ConfigurationTable::instance().get(nodeType))
      mInfoText->setHtml(createInformationMessage(*info));
  });
  // Make sure the configured value is there by default
  sidebarview->setColumnCount(mSettingsManager->appearance().numberOfColumns);

  auto nodes = config[ConfigKeys::NODES];
  if (!nodes.isArray())
    return VoidResult::Failed("nodes must be in a list in the format \"nodes\": []");

  // Every library has a bunch of elements, here we add them.
  for (const auto& value : nodes.toArray())
  {
    if (!value.isObject())
      return VoidResult::Failed("Invalid node format");

    QJsonObject node = value.toObject();
    // LOG_INFO("Loading element: {}", node[ConfigKeys::TYPE].toString());

    // Parse config and make sure it is valid before continuing
    auto nodeConfig = std::make_shared<NodeConfig>(node);
    if (!nodeConfig->isValid())
      return VoidResult::Failed(nodeConfig->errorMessage.toStdString());

    // Initialize the library type
    if (type == ConfigKeys::STRUCTURAL)
      nodeConfig->libraryType = Types::LibraryTypes::STRUCTURAL;
    else if (type == ConfigKeys::BEHAVIOURAL)
      nodeConfig->libraryType = Types::LibraryTypes::BEHAVIOUR;
    else if (type == ConfigKeys::PIPELINE)
      nodeConfig->libraryType = Types::LibraryTypes::PIPELINE;
    else if (type == ConfigKeys::VERIFICATION)
      nodeConfig->libraryType = Types::LibraryTypes::VERIFICATION;

    auto nodeId = QStringLiteral("%1::%2").arg(name, nodeConfig->type);
    nodeConfig->type = nodeId;
    sidebarview->addNode(nodeId, nodeConfig);

    LOG_TRACE("Adding key: {} to the config table", nodeId);
    LOG_ERROR_ON_FAILURE(ConfigurationTable::instance().add(nodeId, nodeConfig));
    LOG_ERROR_ON_FAILURE(maki::TypeRegistry::instance().registerNode(nodeId, NodeSaveInfo(*nodeConfig)));
  }

  return VoidResult();
}

void MainWindow::onActionGenerate(const QString& pipelineId, bool fromScratch)
{
  if (!mPluginPipeline)
  {
    LOG_WARNING("No pipeline available");
    return;
  }

  // If we are running, then we should cancel
  if (mPluginPipeline->isRunning())
  {
    LOG_DEBUG("Plugin pipeline is running, stopping");
    LOG_WARN_ON_FAILURE(mPluginPipeline->abort());
    return;
  }

  QByteArray byteArray;
  QDataStream out(&byteArray, QIODevice::WriteOnly);
  // out << mHostServices->document()->getnodes();

  if (SaveInfo::instance().name.isEmpty() && !onActionSave().IsSuccess())
    return;

  maki::PipelineContext context;
  const auto dir = QDir(mSettingsManager->generation().generationDir + "/" + SaveInfo::instance().name);
  context.buildDir = dir;
  context.projectDir = dir;
  context.addArtifact({
    .id = "maki.nodes",
    .type = "maki",
    .producer = Config::APPLICATION_NAME,
    .paths =
      {
        {"nodes", byteArray.toBase64()},
      },
  });

  mTraceabilityService->reset("maki");

  // Make sure the project exists
  if (!context.buildDir.exists())
    context.buildDir.mkpath(".");

  auto pipeline = SaveInfo::instance().getPipelineWithId(pipelineId);
  if (!pipeline)
  {
    LOG_DEBUG("Could not find pipeline: {}", pipelineId);
    return;
  }

  auto graph = maki::PipelineGraph::fromFlow(*pipeline);
  if (!graph.IsSuccess())
  {
    LOG_ERROR(graph.ErrorMessage());
    return;
  }

  graph.Value().print();

  LOG_ERROR_ON_FAILURE(mPluginPipeline->run(graph.Value(), context, fromScratch));
}

void MainWindow::onActionDeletePipeline(const QString& pipelineId)
{
  auto pipeline = SaveInfo::instance().getPipelineWithId(pipelineId);
  if (!pipeline)
  {
    LOG_WARNING("Could not find pipeline: {}", pipelineId);
    return;
  }

  // Check if the pipeline is currently open
  for (auto* editor : mEditorWorkspace->editors())
  {
    auto editorId = mEditorWorkspace->editorId(editor);
    if (editorId != pipeline->getid())
      continue;

    // Change to the previous tab and remove the pipeline tab
    closeCanvasTab(editor);
    break;
  }

  SaveInfo::instance().removePipeline(pipeline);
}

void MainWindow::onActionRenamePipeline(const QString& pipelineId)
{
  auto pipeline = SaveInfo::instance().getPipelineWithId(pipelineId);
  if (!pipeline)
  {
    LOG_WARNING("No pipeline with id {}", pipelineId);
    return;
  }

  auto name = maki::textPrompt(tr("Pipeline rename"), tr("Choose a new pipeline name"), this);
  if (name.isEmpty())
    return;

  auto exists = maki::anyOf(SaveInfo::instance().pipelines(), [&name](const auto& opt) { return opt->getname() == name; });
  if (exists)
  {
    NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "{}: {}", tr("There is already a pipeline named"), name);
    return;
  }

  pipeline->setName(name);
  SaveInfo::instance().publish(DocumentEvent{.type = DocumentEvent::Type::PipelineModified,
                                             .data = PipelineEvent{
                                               .id = pipeline->getid(),
                                               .name = pipeline->getname(),
                                             }});
  if (mEditorWorkspace)
    mEditorWorkspace->setEditorTitle(pipeline->getid(), pipeline->getname());

  NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), "{}", tr("Pipeline renamed successfully"));
}

void MainWindow::onActionEditPipeline(const QString& pipelineId)
{
  std::shared_ptr<FlowSaveInfo> pipeline;
  for (const auto& p : SaveInfo::instance().pipelines())
  {
    if (p->getid() != pipelineId)
      continue;

    pipeline = p;
    break;
  }

  // If we are dealing with an unknown or new pipeline, we must create it
  if (!pipeline)
  {
    FlowSaveInfo info;
    auto name = maki::textPrompt(tr("Pipeline name"), tr("Choose a pipeline name"), this);
    if (name.isEmpty())
    {
      NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "{}", tr("No name provided"));
      return;
    }

    auto exists = maki::anyOf(SaveInfo::instance().pipelines(), [&name](const auto& opt) { return opt->getname() == name; });
    if (exists)
    {
      NOTIFY_WARNING(Config::APPLICATION_NAME.toStdString(), "{}: {}", tr("There is already a pipeline named"), name);
      return;
    }

    pipeline = std::make_shared<FlowSaveInfo>(info);
    pipeline->setId(QUuid::createUuid().toString());
    pipeline->setName(name);

    SaveInfo::instance().addPipeline(pipeline);
  }

  // Check if the pipeline is already open
  for (const auto* editor : mEditorWorkspace->editors())
  {
    auto editorId = mEditorWorkspace->editorId(editor);
    if (editorId != pipeline->getid())
      continue;

    mEditorWorkspace->activateEditor(editorId);
    return;
  }

  CanvasView* newView = new CanvasView(mEditorWorkspace);
  PipelineCanvas* pipelineCanvas = new PipelineCanvas(pipeline, mRouter, newView);
  bindCanvas(pipelineCanvas);
  newView->setScene(pipelineCanvas);
  pipelineCanvas->populate(*pipeline);

  BreadcrumbWidget::createForEditor(newView, SaveInfo::instance().name);
  mEditorWorkspace->addEditor(pipeline->getid(), newView, pipeline->getname(), QIcon(":/icons/pipeline.svg"), true);
  mEditorWorkspace->activateEditor(pipelineId);
}

void MainWindow::onActionNew(const QString& templateName)
{
  if (!mSaveHandler)
  {
    LOG_WARNING("System not initialized");
    return;
  }

  // Repopulate the canvas
  SaveInfo emptySave;
  SaveInfo::instance().reset();
  SaveInfo::instance().publish(DocumentEvent{.type = DocumentEvent::Type::DocumentReset});

  // Gotta make sure we don't save over an old file
  mSaveHandler->newFileCreated();

  for (auto* editor : mEditorWorkspace->editors())
  {
    if (auto view = qobject_cast<CanvasView*>(editor))
      if (auto* scene = qobject_cast<Canvas*>(view->scene()))
        scene->loadFromSave(emptySave);

    const auto tabId = mEditorWorkspace->editorId(editor);
    if (tabId != Config::MAIN_CANVAS)
      closeCanvasTab(editor);
  }

  maki::TypeRegistry::instance().removeUserTypes();
  if (mMissionParameters)
    mMissionParameters->documentUpdated();

  if (!templateName.isEmpty())
    onActionLoad(templateName, true);
  else
    NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), "{}", tr("Created new project"));
}

void MainWindow::onActionExit()
{
  QCoreApplication::quit();
}

void MainWindow::onActionRestart()
{
  LOG_DEBUG("Restart requested");
  // Prepare to start a new instance of MAKI
  QObject::connect(qApp, &QCoreApplication::aboutToQuit, [] {
    const QString program = QCoreApplication::applicationFilePath();
    const QStringList args = QCoreApplication::arguments().mid(1);

    QProcess::startDetached(program, args);
  });

  // Quit from the running instance
  onActionExit();
}

VoidResult MainWindow::onActionSave()
{
  if (!mSaveHandler)
    return VoidResult::Failed("System not initialized");

  auto saved = mSaveHandler->saveProject(SaveInfo::instance());
  if (saved)
    NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), "{}: {}", tr("Saved project"), SaveInfo::instance().name);
  else
    NOTIFY_ERROR(Config::APPLICATION_NAME.toStdString(), "{}: {}\n{}", tr("Could not save project"), SaveInfo::instance().name, saved.ErrorMessage());

  return saved;
}

void MainWindow::onActionSaveAs()
{
  if (!mSaveHandler)
  {
    LOG_WARNING("System not initialized");
    return;
  }

  auto saved = mSaveHandler->saveProjectAs(SaveInfo::instance());
  if (saved)
    NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), "{}: {}", tr("Saved project"), SaveInfo::instance().name);
  else
    NOTIFY_ERROR(Config::APPLICATION_NAME.toStdString(), "{}: {}\n{}", tr("Could not save project"), SaveInfo::instance().name, saved.ErrorMessage());
}

void MainWindow::onActionLoad(const QString& filename, bool fromTemplate)
{
  if (!mSaveHandler)
  {
    LOG_WARNING("System not initialized");
    return;
  }

  if (filename.isEmpty())
  {
    mSaveHandler->loadProject();
    return;
  }

  LOG_INFO("Loading project: {}", filename);

  // Clear the previous types and parameters
  maki::TypeRegistry::instance().removeUserTypes();
  auto loaded = mSaveHandler->loadProject(filename);
  if (!loaded.IsSuccess())
  {
    onFileLoaded(filename, SaveInfo(), QString::fromStdString(loaded.ErrorMessage()), fromTemplate);
    return;
  }

  auto info = loaded.Value();
  onFileLoaded(filename, info, "", fromTemplate);
}

void MainWindow::onFileLoaded(const QString& file, const SaveInfo& info, const QString& error, bool fromTemplate)
{
  if (!error.isEmpty())
  {
    NOTIFY_ERROR(Config::APPLICATION_NAME.toStdString(), "{}.\n{}", tr("Failed to load project"), error);
    return;
  }

  if (mSettingsManager && !fromTemplate)
    mSettingsManager->addRecentFile(file);

  // Close all tabs except the first
  mEditorWorkspace->closeAllExcept(Config::MAIN_CANVAS);

  // Clear the storage so it can be populated by the canvas
  SaveInfo::instance() = info;
  SaveInfo::instance().setScheduler(mDocumentScheduler);

  // Repopulate the canvas (and the storage)
  rootCanvas()->loadFromSave(SaveInfo::instance());

  if (mMissionParameters)
    mMissionParameters->documentUpdated();

  GeneralSettings general = mSettingsManager->general();
  general.lastOpenFileDir = mSaveHandler->lastDir();
  mSettingsManager->setGeneral(general);
  LOG_WARN_ON_FAILURE(mSettingsManager->applySettings());

  // Make sure the menus are updated
  SaveInfo::instance().publish(DocumentEvent{.type = DocumentEvent::Type::DocumentReplaced});

  if (mSystemMenu)
    mSystemMenu->collapseAll();

  // For now, on load, always focus on the main canvas
  if (mEditorWorkspace)
    mEditorWorkspace->activateEditor(Config::MAIN_CANVAS);

  if (fromTemplate)
  {
    SaveInfo::instance().rootPath.clear();
    SaveInfo::instance().name.clear();
    SaveInfo::instance().version.clear();
    SaveInfo::instance().saveFile.clear();
  }
  else
  {
    NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), "{}: {}", tr("Loaded project"), SaveInfo::instance().name.toStdString());
  }

  if (auto* crumb = breadcrumb(); crumb)
    crumb->setProject(SaveInfo::instance().name);

  LOG_INFO("Project with {} nodes after", SaveInfo::instance().getnodes().size());
}

void MainWindow::onNodeSelected(const QString& nodeId, bool selected)
{
  if (!nodeId.isEmpty())
  {
    if (const auto node = SaveInfo::instance().getNodeWithId(nodeId))
    {
      if (auto info = ConfigurationTable::instance().get(node->getnodeId()))
        mInfoText->setHtml(createInformationMessage(*info));

      if (auto* crumb = breadcrumb(); crumb)
        crumb->setBlock(node->getNodeName(), canvas()->type());
    }
  }
  else
  {
    if (mSettingsManager->general().showWelcomeMessage)
      mInfoText->setHtml(createDefaultMessage());
    else
      mInfoText->clear();

    if (auto* crumb = breadcrumb(); crumb)
      crumb->setBlock("", canvas()->type());
  }

  LOG_WARN_ON_FAILURE(mPropertiesMenu->onNodeSelected(nodeId, selected));
}

void MainWindow::onCanvasTabChanged(const QString& text, QWidget* widget)
{
  if (widget)
    LOG_DEBUG("Canvas tab changed: {}", widget->metaObject()->className());

  CanvasView* newCanvas = qobject_cast<CanvasView*>(widget);
  if (!newCanvas)
    return;

  mActiveCanvas = qobject_cast<Canvas*>(newCanvas->scene());
  if (!canvas())
    return;

  auto libIndex = libraryTypeToIndex(canvas()->type());
  mPalette->setCurrentIndex(libIndex);

  auto activeStack = canvas()->undoStack();
  if (!mUndoGroup->stacks().contains(activeStack))
    mUndoGroup->addStack(activeStack);

  mUndoGroup->setActiveStack(activeStack);
  mPropertiesMenu->setUndoStack(activeStack);

  showTabForLibrary(canvas()->type());
  if (auto* crumb = breadcrumb(); crumb)
    crumb->setTab(text, canvas()->type());

  // Select the first available node
  auto existing = maki::findIfPtr(canvas()->selectedItems(), [](const auto& opt) { return opt->type() == NodeItem::Type; });
  if (auto* nodeItem = qgraphicsitem_cast<NodeItem*>(existing))
    onNodeSelected(nodeItem->id(), true);
}

void MainWindow::closeCanvasTab(QWidget* page)
{
  if (!page)
    return;

  const auto editorId = mEditorWorkspace->editorId(page);
  if (editorId.isEmpty())
    return;

  if (CanvasView* closedCanvas = qobject_cast<CanvasView*>(page); closedCanvas)
  {
    auto toBeRemoved = qobject_cast<Canvas*>(closedCanvas->scene());
    mUndoGroup->removeStack(toBeRemoved->undoStack());

    if (mPropertiesMenu)
      mPropertiesMenu->onNodeSelected(nullptr, false);

    // If we are closing the currently focused canvas, we need to unbind its callbacks
    if (toBeRemoved->id() == canvas()->id())
      unbindCanvas(toBeRemoved);
  }
  // else if (PluginView* pluginView = qobject_cast<PluginView*>(page); pluginView)
  // {
  //   Q_UNUSED(pluginView);
  // }
  // else if (QPlainTextEdit* textView = qobject_cast<QPlainTextEdit*>(page); textView)
  // {
  //   LOG_DEBUG("Closing editor tab");
  //   Q_UNUSED(textView);
  // }

  mEditorWorkspace->closeEditor(editorId);
}

void MainWindow::onOpenFlow(std::shared_ptr<FlowSaveInfo> flow, const QString& nodeId, const maki::FocusProperties& properties)
{
  if (!flow)
  {
    LOG_INFO("No information provided, cannot open the flow");
    return;
  }

  // Check if the flow is already open in some tab
  const QString tabId = QString::fromStdString(std::format("{}_{}", flow->getid(), nodeId));
  for (const auto* editor : mEditorWorkspace->editors())
  {
    auto editorId = mEditorWorkspace->editorId(editor);
    LOG_DEBUG("Trying to open: {} vs {}", editorId, tabId);
    if (editorId != tabId)
      continue;

    mEditorWorkspace->activateEditor(editorId);
    return;
  }

  CanvasView* newView = new CanvasView(mEditorWorkspace);
  BehaviourCanvas* behaviourCanvas = new BehaviourCanvas(flow, nodeId, mRouter, newView);
  bindCanvas(behaviourCanvas);
  newView->setScene(behaviourCanvas);

  // Change to respective tabs
  auto index = libraryTypeToIndex(behaviourCanvas->type());
  mPalette->setCurrentIndex(index);

  BreadcrumbWidget::createForEditor(newView, SaveInfo::instance().name);
  mEditorWorkspace->addEditor(tabId, newView, flow->getname(), QIcon(":/icons/behaviour.svg"), true);
  mEditorWorkspace->activateEditor(tabId);

  // Populate after creation
  behaviourCanvas->populate(*flow);
  behaviourCanvas->centerOnNodes();
}

void MainWindow::onOpenVerificationProperty(std::shared_ptr<FlowSaveInfo> info, const QString& ownerId, const maki::FocusProperties& properties)
{
  if (!info)
  {
    LOG_INFO("No information provided, cannot open the verification property editor");
    return;
  }

  // Check if the editor is already open
  for (const auto* editor : mEditorWorkspace->editors())
  {
    auto editorId = mEditorWorkspace->editorId(editor);
    if (editorId != info->getid())
      continue;

    mEditorWorkspace->activateEditor(editorId);
    return;
  }

  // Otherwise just create it
  CanvasView* newView = new CanvasView(mEditorWorkspace);
  VerificationCanvas* verificationCanvas = new VerificationCanvas(info, ownerId, mRouter, newView);
  bindCanvas(verificationCanvas);
  newView->setScene(verificationCanvas);

  BreadcrumbWidget::createForEditor(newView, SaveInfo::instance().name);
  mEditorWorkspace->addEditor(info->getid(), newView, info->getname(), QIcon(":/icons/verification.svg"), true);
  mEditorWorkspace->activateEditor(info->getid());

  verificationCanvas->populate(*info);
  verificationCanvas->centerOnNodes();
}

void MainWindow::focusOn(const QString& nodeId, const QString& flowId, const maki::FocusProperties& properties)
{
  LOG_DEBUG("focusOn with node: '{}' and flow: {}, reason: {}", nodeId, flowId, (int)properties.reason);
  // TODO: This is a temporary fix, we should probably handle it elsewhere
  if (properties.reason == maki::FocusReason::VERIFICATION)
  {
    if (mSettingsManager && !mSettingsManager->generation().focusOnVerification)
    {
      if (auto nodeInfo = SaveInfo::instance().getNodeWithId(nodeId); nodeInfo)
      {
        auto verificationValue = maki::Value::createString(Types::VerificationStatusToString(properties.verificationStatus));
        LOG_DEBUG("Verification message: {}", properties.message);
        nodeInfo->setProperty("status", verificationValue);
        return;
      }
    }
  }

  // If we are focusing on a behaviour node
  if (!nodeId.isEmpty() && !flowId.isEmpty())
  {
    // Try to find a flow with this node, if it exists
    QString tabId = "";
    const auto pipeline = SaveInfo::instance().getPipelineWithId(flowId);
    if (pipeline)
    {
      // Synchronously open the pipeline
      onActionEditPipeline(pipeline->getid());
      tabId = pipeline->getid();
    }
    else if (auto flow = SaveInfo::instance().getVerificationPropertyWithId(flowId); flow)
    {
      // Open flow expects the node id of the flow owner but we want to focus on a flow child.
      // These events (open and focus) must thus be separated
      onOpenVerificationProperty(flow, flow->getowner(), properties);
      tabId = flow->getid();
    }
    else if (auto flow = SaveInfo::instance().getFlowWithId(flowId); flow)
    {
      // Open flow expects the node id of the flow owner but we want to focus on a flow child.
      // These events (open and focus) must thus be separated
      onOpenFlow(flow, flow->getowner(), properties);
      tabId = QString::fromStdString(std::format("{}_{}", flowId, flow->getowner()));
    }

    if (auto* canvas = tabId.isEmpty() ? nullptr : getCanvasWithId(tabId); canvas)
      canvas->focusOnNode(nodeId, properties);
  }
  // If we are focusing on a structural node
  else if (flowId.isEmpty() && !nodeId.isEmpty())
  {
    // Try to find a flow with this node, if it exists
    const auto pipeline = SaveInfo::instance().getPipelineWithNode(nodeId);
    if (pipeline)
    {
      // Synchronously open the pipeline
      onActionEditPipeline(pipeline->getid());

      // Then focus on the node
      if (auto* canvas = getCanvasWithId(pipeline->getid()))
        canvas->focusOnNode(nodeId, properties);

      return;
    }

    const auto flow = SaveInfo::instance().getFlowWithNode(nodeId);
    if (flow)
    {
      focusOn(nodeId, flow->getid(), properties);
      return;
    }

    mEditorWorkspace->activateEditor(Config::MAIN_CANVAS);
    rootCanvas()->focusOnNode(nodeId, properties);
  }
  // If we are focusing on a flow
  else if (!flowId.isEmpty() && nodeId.isEmpty())
  {
    auto flow = SaveInfo::instance().getFlowWithId(flowId);
    if (!flow)
      return;

    onOpenFlow(flow, flow->getowner(), properties);

    const QString tabId = QString::fromStdString(std::format("{}_{}", flowId, flow->getowner()));
    if (auto* canvas = getCanvasWithId(tabId))
      canvas->focusOnNode(nodeId, properties);
  }
}

Canvas* MainWindow::getCanvasWithId(const QString& canvasId) const
{
  if (!mEditorWorkspace)
    return nullptr;

  if (auto* view = qobject_cast<CanvasView*>(mEditorWorkspace->findEditor(canvasId)))
    return qobject_cast<Canvas*>(view->scene());

  return nullptr;
}

void MainWindow::addPluginTab(const QString& name, PluginView* view)
{
  mEditorWorkspace->addEditor(name, view, name, QIcon(":/icons/plugin.svg"), true);
  mEditorWorkspace->activateEditor(name);
}

void MainWindow::removePluginTab(PluginView* view)
{
  closeCanvasTab(view);
}

void MainWindow::addEditorTab(QPlainTextEdit* editorTab)
{
  for (auto* editor : mEditorWorkspace->editors())
  {
    if (auto* textEditor = qobject_cast<QPlainTextEdit*>(editor))
    {
      const auto editorId = mEditorWorkspace->editorId(editor);
      textEditor->setPlainText(editorTab->toPlainText());
      mEditorWorkspace->setEditorTitle(editorId, editorTab->accessibleName());
      mEditorWorkspace->activateEditor(editorId);
      return;
    }
  }

  mEditorWorkspace->addEditor("text_editor", editorTab, editorTab->accessibleName(), QIcon(":/icons/file.svg"));
  mEditorWorkspace->activateEditor("text_editor");
}

int MainWindow::libraryTypeToIndex(Types::LibraryTypes type) const
{
  switch (type)
  {
    case Types::LibraryTypes::STRUCTURAL:
      return 0;
    case Types::LibraryTypes::BEHAVIOUR:
      return 1;
    case Types::LibraryTypes::PIPELINE:
      return 2;
    case Types::LibraryTypes::VERIFICATION:
      return 3;
    default:
      LOG_ERROR("Unknown library type");
      return 0;
  }
}

void MainWindow::showTabForLibrary(const Types::LibraryTypes type)
{
  if (!mPalette)
    return;

  const auto newIndex = libraryTypeToIndex(type);
  for (int i = 0; i < mPalette->count(); ++i)
    mPalette->setTabVisible(i, i == newIndex);

  mPalette->setCurrentIndex(newIndex);
}

void MainWindow::showAboutDialog()
{
  oclero::qlementine::AboutDialog dialog(this);

  dialog.setIcon(QApplication::windowIcon());
  dialog.setApplicationName(QApplication::applicationName());
  dialog.setApplicationVersion(QApplication::applicationVersion());

  dialog.setDescription("A low-code development platform for modelling, orchestrating, "
                        "simulating, and verifying component-based systems.");

  dialog.setWebsiteUrl(Config::MAKI_WEBSITE);
  dialog.setLicense("MIT License");
  dialog.setCopyright("© 2026 Felipe Xavier");

  dialog.addSocialMediaLink("GitHub", "https://github.com/FelipeACXavier", QIcon(":/icons/github.svg"));
  dialog.addSocialMediaLink("Research", "https://research.tue.nl/nl/persons/felipe-de-azeredo-coutinho-xavier/", QIcon(":/icons/research.svg"));
  dialog.addSocialMediaLink("Website", "https://felipeacxavier.github.io", QIcon(":/icons/me.svg"));

  dialog.exec();
}

VoidResult MainWindow::loadLastSession()
{
  if (mSettingsManager->general().recentFiles.empty())
    return VoidResult::Failed("No file to load");

  const auto toLoad = mSettingsManager->general().recentFiles.front();
  QFileInfo info(toLoad);
  if (!info.exists())
    return VoidResult::Failed("Project file {} does not exist", toLoad);

  onActionLoad(toLoad);

  return VoidResult();
}

void MainWindow::createFlow(const QString& ownerNodeId)
{
  const auto nodeInfo = SaveInfo::instance().getNodeWithId(ownerNodeId);
  if (!nodeInfo)
    return;

  auto* dialog = new EventDialog(tr("Create flow"), this);
  dialog->setAttribute(Qt::WA_DeleteOnClose);

  auto flowConfig = std::make_shared<FlowSaveInfo>();
  dialog->setup(flowConfig, tr("Create"));
  connect(dialog, &QDialog::accepted, this, [this, dialog, nodeInfo] {
    auto info = dialog->getInfo();
    if (!info)
      return;

    auto existingFlow = maki::findIf(nodeInfo->getflows() + nodeInfo->getevents(),
                                     [&info](const auto& opt) { return opt->getname() == info->getname() && opt->getid() != info->getid(); });
    if (existingFlow)
    {
      if (maki::errorPrompt(tr("A flow with the same name already exists"), tr("Would you like to open it?")))
        if (auto flowInfo = std::dynamic_pointer_cast<FlowSaveInfo>(*existingFlow); flowInfo)
          onOpenFlow(flowInfo, nodeInfo->getid(), maki::FocusProperties::internal());

      return;
    }

    SaveInfo::instance().addFlowToNode(nodeInfo->getid(), info, true);
  });

  dialog->open();
}

BreadcrumbWidget* MainWindow::breadcrumb() const
{
  return BreadcrumbWidget::fromEditor(mEditorWorkspace->activeEditor());
}

void MainWindow::startFirstTour(bool onStartUp)
{
  if (!onStartUp || mSettingsManager->general().showTourOnStart)
  {
    auto saveTourConfig = [this, onStartUp]() {
      if (!onStartUp)
        return;

      const bool showTour = maki::confirmationPrompt(tr("Show the Quick Start Tour on startup?"), tr("Show"), tr("Don't show"),
                                                     tr("You can always start it again from the Help menu or enable it in the settings"));

      if (!showTour)
      {
        auto general = mSettingsManager->general();
        general.showTourOnStart = false;
        mSettingsManager->setGeneral(general);
        LOG_WARN_ON_FAILURE(mSettingsManager->applySettings());
      }
    };

    // Make sure we don't create multiple connects
    if (mTourGuide)
    {
      disconnect(mTourGuide.get(), &ITour::tourFinished, this, nullptr);
      disconnect(mTourGuide.get(), &ITour::tourCancelled, this, nullptr);
      mTourGuide.reset();
    }

    mTourGuide = std::make_shared<FirstTour>(this);
    connect(mTourGuide.get(), &ITour::tourFinished, this, [saveTourConfig] {
      NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), tr("Tour completed").toStdString());

      saveTourConfig();
    });
    connect(mTourGuide.get(), &ITour::tourCancelled, this, [saveTourConfig] {
      NOTIFY_INFO(Config::APPLICATION_NAME.toStdString(), tr("Tour cancelled").toStdString());

      saveTourConfig();
    });
    mTourGuide->startTour();
  }
}
