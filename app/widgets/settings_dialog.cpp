#include "settings_dialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QSvgWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QVBoxLayout>
#include <oclero/qlementine/widgets/IconWidget.hpp>
#include <oclero/qlementine/widgets/Label.hpp>

#include "app_configs.h"
#include "app_paths.h"
#include "canvas/edge_router.h"
#include "frame.h"
#include "logging.h"
#include "macros.h"
#include "style_helpers.h"
#include "widget_factory.h"

SettingsDialog::SettingsDialog(const QString& title, std::shared_ptr<SettingsManager> manager, std::shared_ptr<LanguageManager> languageManager,
                               QWidget* parent)
    : BaseDialog(title, 0.5, 0.6, parent)
    , mSettingsManager(manager)
    , mLanguageManager(languageManager)
{
  auto* mainLayout = new QHBoxLayout();
  mainLayout->setSpacing(0);

  // Left: navigation list
  mPageSelector = new QTreeWidget(this);
  mPageSelector->setObjectName("SettingsList");
  mPageSelector->setHeaderHidden(true);
  mPageSelector->setIconSize(Config::SMALL_BUTTON_SIZE);
  mPageSelector->setIndentation(14);
  mPageSelector->setRootIsDecorated(true);
  mPageSelector->setItemsExpandable(true);
  mPageSelector->setExpandsOnDoubleClick(false);  // single click selects
  mPageSelector->setFocusPolicy(Qt::NoFocus);
  mPageSelector->setUniformRowHeights(true);
  mPageSelector->setFixedWidth(size().width() / 5);

  // Right: stacked mPages
  mPages = new QStackedWidget(this);
  mPages->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  // Add categories
  LOG_WARN_ON_FAILURE(createGeneralPage());
  LOG_WARN_ON_FAILURE(createAppearancePage());
  LOG_WARN_ON_FAILURE(createGenerationPage());
  LOG_WARN_ON_FAILURE(createPluginPages());

  mainLayout->addWidget(mPageSelector);
  mainLayout->addWidget(mPages);

  // Select page when user clicks an item
  connect(mPageSelector, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* current, QTreeWidgetItem* /* previous */) {
    if (!current)
      return;

    // Non-leaf category items may not map to a page.
    const auto pageIndex = current->data(0, Qt::UserRole).toInt();
    if (pageIndex >= 0)
      mPages->setCurrentIndex(pageIndex);
  });

  layout()->addLayout(mainLayout);

  const auto* buttonBox = createButtons("Apply", "Close");
  connect(buttonBox, &QDialogButtonBox::accepted, this, &SettingsDialog::apply);
  connect(buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);

  apply();
}

SettingsDialog::SelectorPage SettingsDialog::addPage(const QString& pageName, const QString& iconName, std::function<void()> resetCallback,
                                                     QTreeWidgetItem* parent)
{
  QWidget* page = new QWidget(this);
  page->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  QVBoxLayout* layout = new QVBoxLayout(page);
  layout->setContentsMargins(6, 6, 6, 6);

  auto* headerRow = new QHBoxLayout();
  headerRow->setContentsMargins(10, 0, 10, 0);

  auto icon = iconFromTheme(iconName, true);
  auto iconPath = iconPathFromTheme(iconName);

  // We use an svg widget here so we can show the icon colours
  auto* titleIcon = new QSvgWidget(iconPath, page);
  titleIcon->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
  auto* title = new oclero::qlementine::Label(pageName, page);
  title->setRole(oclero::qlementine::TextRole::H3);

  auto* resetButton = new QPushButton(page);
  resetButton->setText(" " + tr("Reset"));
  resetButton->setToolTip(tr("Reset settings for this page"));
  resetButton->setIcon(QIcon(":/icons/reset.svg"));

  connect(resetButton, &QPushButton::pressed, resetCallback);

  headerRow->addWidget(titleIcon, 0, Qt::AlignVCenter);
  headerRow->addWidget(title);
  headerRow->addStretch();
  headerRow->addWidget(resetButton);

  QFrame* line = new QFrame(page);
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  // Content layout
  auto scrollArea = new QScrollArea(this);
  scrollArea->setWidgetResizable(true);
  scrollArea->setFrameShape(QFrame::NoFrame);
  scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  scrollArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  auto content = new QWidget(this);
  content->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

  auto contentLayout = new QVBoxLayout(content);
  contentLayout->setContentsMargins(20, 5, 20, 5);
  contentLayout->setObjectName("ContentArea");

  scrollArea->setWidget(content);

  layout->addLayout(headerRow);
  layout->addWidget(line);
  layout->addWidget(scrollArea);

  // Add page to the collection of pages
  int index = mPages->addWidget(page);

  // Update the selector with new page)
  auto* selector = parent == nullptr ? new QTreeWidgetItem(mPageSelector) : new QTreeWidgetItem(parent);
  selector->setText(0, pageName);
  selector->setData(0, Qt::UserRole, index);
  selector->setIcon(0, icon);

  return SelectorPage{selector, page};
}

VoidResult SettingsDialog::createGeneralPage()
{
  auto generalSettings = mSettingsManager->general();
  auto [selector, page] = addPage(tr("General"), "general", [this] {
    auto defaultSettings = GeneralSettings();

    mAutosaveMinutes->setValue(defaultSettings.autosaveIntervalMinutes);
    mAutosaveEnabled->setValue(defaultSettings.autosaveEnabled);
    mRecentHistorySize->setValue(defaultSettings.recentHistorySize);
    mLogHistorySize->setValue(defaultSettings.maximumLogHistory);
    mShowLogFile->setValue(defaultSettings.showLogFile);
    mShowLogLine->setValue(defaultSettings.showLogLine);
    mPersistentNotifications->setValue(defaultSettings.persistentNotifications);
    mNotificationFadeTime->setValue(defaultSettings.notificationFadeTime);
    mRestoreLastSession->setValue(defaultSettings.restoreLastSession);
    mConfirmOnClose->setValue(defaultSettings.confirmOnCloseWithExecution);
    mEnableDebugLogs->setValue(defaultSettings.enableDebugLogs);

    mSettingsManager->setGeneral(defaultSettings);
  });

  maki::WidgetAlignment alignment = {
    .type = maki::WidgetAlignment::Type::INLINE,
    .direction = maki::WidgetAlignment::Direction::SPREAD,
    .labelWidth = 300,
  };
  auto languageLayout = new maki::WidgetGroup(tr("Language"), page);
  mLanguageCombo = new maki::SelectorWidget(tr("Set language"), alignment, page);
  for (const LanguageManager::LanguageOption& info : mLanguageManager->availableLanguages())
    mLanguageCombo->addItem(info.label, info.code);

  mLanguageCombo->setValue(generalSettings.language);
  mLanguageCombo->addDescription(tr("Requires a restart to take full effect"));

  languageLayout->addWidget(mLanguageCombo);

  mAutosaveMinutes = new maki::SpinWidget(tr("Autosave interval"), generalSettings.autosaveIntervalMinutes, page, alignment, 1, 120);
  mAutosaveMinutes->addDescription("Between 1 and 120 minutes");
  mAutosaveMinutes->setSuffix(" minutes");
  mAutosaveEnabled = new maki::BooleanWidget(tr("Enable autosave"), generalSettings.autosaveEnabled, alignment, page);

  auto autoSaveLayout = new maki::WidgetGroup(tr("Autosave"), page);
  autoSaveLayout->addWidget(mAutosaveEnabled);
  autoSaveLayout->addWidget(mAutosaveMinutes);

  mRecentHistorySize = new maki::IntegerWidget(tr("Recent History Size"), QString::number(generalSettings.recentHistorySize), alignment, page, INT32_MIN,
                                               INT32_MAX);

  mRestoreLastSession = new maki::BooleanWidget(tr("Restore last session on startup"), generalSettings.restoreLastSession, alignment, page);
  mConfirmOnClose = new maki::BooleanWidget(tr("Confirm before closing editor with running execution"), generalSettings.confirmOnCloseWithExecution, alignment,
                                            page);
  mShowWelcomeMessage = new maki::BooleanWidget(tr("Show welcome message"), generalSettings.showWelcomeMessage, alignment, page);
  mShowTourOnStart = new maki::BooleanWidget(tr("Show Quick Start Tour on startup"), generalSettings.showTourOnStart, alignment, page);

  auto closingLayout = new maki::WidgetGroup(tr("Opening/Closing"), page);
  closingLayout->addWidget(mRestoreLastSession);
  closingLayout->addWidget(mConfirmOnClose);
  closingLayout->addWidget(mShowWelcomeMessage);
  closingLayout->addWidget(mShowTourOnStart);
  closingLayout->addWidget(mRecentHistorySize);

  mEnableDebugLogs = new maki::BooleanWidget(tr("Enable debug logs"), generalSettings.enableDebugLogs, alignment, page);
  mLogHistorySize = new maki::IntegerWidget(tr("Log History Size"), QString::number(generalSettings.maximumLogHistory), alignment, page, 250, INT32_MAX);
  mLogHistorySize->addDescription(tr("A large value may require a higher memory usage"));

  mShowLogFile = new maki::BooleanWidget(tr("Show file in log table"), generalSettings.showLogFile, alignment, page);
  mShowLogLine = new maki::BooleanWidget(tr("Show line in log table"), generalSettings.showLogLine, alignment, page);

  mPersistentNotifications = new maki::BooleanWidget(tr("Persistent notifications"), generalSettings.persistentNotifications, alignment, page);
  connect(mPersistentNotifications, &maki::BooleanWidget::valueChanged, this, [this](const bool persistent) {
    if (mNotificationFadeTime)
      mNotificationFadeTime->setEnabled(!persistent);
  });

  mNotificationFadeTime = new maki::SpinWidget(tr("Notification time"), generalSettings.notificationFadeTime, page, alignment, 1000, 20000);
  mNotificationFadeTime->addDescription(tr("This is only enabled if the notifications are not persistent"));
  mNotificationFadeTime->setSuffix(" " + tr("ms"));
  mNotificationFadeTime->setEnabled(!mPersistentNotifications->getValue());

  auto logLayout = new maki::WidgetGroup(tr("Logging"), page);
  logLayout->addWidget(mEnableDebugLogs);
  logLayout->addWidget(mLogHistorySize);
  logLayout->addWidget(mShowLogFile);
  logLayout->addWidget(mShowLogLine);

  auto notificationsLayout = new maki::WidgetGroup(tr("Notifications"), page);
  notificationsLayout->addWidget(mPersistentNotifications);
  notificationsLayout->addWidget(mNotificationFadeTime);

  QVBoxLayout* layout = page->findChild<QVBoxLayout*>("ContentArea");
  layout->addWidget(languageLayout);
  layout->addWidget(autoSaveLayout);
  layout->addWidget(closingLayout);
  layout->addWidget(logLayout);
  layout->addWidget(notificationsLayout);
  layout->addStretch();

  return VoidResult();
}

VoidResult SettingsDialog::createAppearancePage()
{
  auto appearance = mSettingsManager->appearance();
  auto [selector, page] = addPage(tr("Appearance"), "appearance", [this] {
    auto defaultSettings = AppearanceSettings();

    mThemeCombo->setValue(defaultSettings.theme);
    mNativeMenuBar->setValue(defaultSettings.nativeMenuBar);
    mUiScale->setValue(defaultSettings.uiScalePercent);
    mNodeCornerRadius->setValue(defaultSettings.nodeCornerRadius);
    mNumberOfColumns->setValue(defaultSettings.numberOfColumns);
    mNumberOfTaskColumns->setValue(defaultSettings.numberOfColumnsTask);
    mShowGrid->setValue(defaultSettings.showCanvasGrid);
    mStartLogTableFilters->setValue(defaultSettings.startLogFilterExpanded);
    mTransitionShape->setValue(EdgeRouter::optionToString(defaultSettings.edgeShape));

    mSettingsManager->setAppearance(defaultSettings);
  });

  maki::WidgetAlignment alignment = {
    .type = maki::WidgetAlignment::Type::INLINE,
    .direction = maki::WidgetAlignment::Direction::SPREAD,
    .labelWidth = 300,
  };

  mThemeCombo = new maki::SelectorWidget(tr("Theme"), alignment, page);
  for (const auto& info : mSettingsManager->availableThemes())
    mThemeCombo->addItem(info.meta.name, info.meta.name);

  mThemeCombo->setValue(appearance.theme);
  connect(mThemeCombo, &maki::SelectorWidget::valueChanged, [this](const QString& themeName) {
    if (!mThemeEditor)
      return;

    auto theme = mSettingsManager->themeByName(themeName);
    if (theme.IsSuccess())
      mThemeEditor->setTheme(theme.Value());
  });

  mNativeMenuBar = new maki::BooleanWidget(tr("Use native menubar"), appearance.nativeMenuBar, alignment, page);

  mUiScale = new maki::SpinWidget(tr("UI scale"), appearance.uiScalePercent, page, alignment, 80, 200);
  mUiScale->setSuffix(" %");

  mNodeCornerRadius = new maki::SpinWidget(tr("Node corner radius"), appearance.nodeCornerRadius, page, alignment, 0, 30);
  mNodeCornerRadius->setSuffix(" pixels");

  mNumberOfColumns = new maki::SpinWidget(tr("Number of columns in the node palette"), appearance.numberOfColumns, page, alignment, 1, 4);
  mNumberOfColumns->setSuffix(" " + tr("columns"));
  mNumberOfColumns->addDescription(tr("Note: The width of the palette will not update automatically"));

  mNumberOfTaskColumns = new maki::SpinWidget(tr("Number of columns in the task node"), appearance.numberOfColumnsTask, page, alignment, 1, 4);
  mNumberOfTaskColumns->setSuffix(" " + tr("columns"));

  mTransitionShape = new maki::SelectorWidget(tr("Shape of the transtion edges"), alignment, page);
  for (int i = (int)EdgeRouter::Option::DIRECT; i < (int)EdgeRouter::Option::OGDF; ++i)
    mTransitionShape->addItem(EdgeRouter::optionToString((EdgeRouter::Option)i), i);
  mTransitionShape->setValue(EdgeRouter::optionToString(appearance.edgeShape));

  mShowGrid = new maki::BooleanWidget(tr("Show canvas grid"), appearance.showCanvasGrid, alignment, page);
  mStartLogTableFilters = new maki::BooleanWidget(tr("Show log table filters on start"), appearance.startLogFilterExpanded, alignment, page);

  auto* editorGroup = new maki::WidgetGroup(tr("UI changes"), page);
  editorGroup->addWidget(mThemeCombo);
  editorGroup->addWidget(mNativeMenuBar);
  editorGroup->addWidget(mUiScale);
  editorGroup->addWidget(mShowGrid);
  editorGroup->addWidget(mStartLogTableFilters);
  editorGroup->addWidget(mNodeCornerRadius);
  editorGroup->addWidget(mNumberOfColumns);
  editorGroup->addWidget(mNumberOfTaskColumns);
  editorGroup->addWidget(mTransitionShape);

  auto themeLayout = new maki::WidgetGroup(tr("Theme editor"), page);
  auto* qlementineStyle = oclero::qlementine::appStyle();
  if (qlementineStyle)
  {
    auto themeResult = mSettingsManager->themeByName(appearance.theme);
    if (themeResult.IsSuccess())
      mTheme = themeResult.Value();

    auto* editorFrame = new StyledFrame(page);
    editorFrame->setBackgroundRole(StyledFrame::BackgroundRole::Base);
    editorFrame->setBorderRole(StyledFrame::BorderRole::Mid);
    editorFrame->setRadius(mTheme.borderRadius);
    editorFrame->setBorderWidth(mTheme.borderWidth);
    editorFrame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    QVBoxLayout* editorLayout = new QVBoxLayout(editorFrame);
    editorLayout->setContentsMargins(4, 4, 4, 4);
    editorFrame->setLayout(editorLayout);

    mThemeEditor = new oclero::qlementine::ThemeEditorWidget(editorFrame);
    mThemeEditor->setDefaultPath(AppPaths::userThemes());

    connect(mThemeEditor, &oclero::qlementine::ThemeEditorWidget::themeChanged, [this](const oclero::qlementine::Theme& theme) {
      LOG_TRACE("Theme updated");
      mTheme = theme;
    });
    connect(mThemeEditor, &oclero::qlementine::ThemeEditorWidget::themeSaved, [this](const QString& path, const oclero::qlementine::Theme& theme) {
      LOG_TRACE("Theme saved: {}", path);
      mThemeCombo->addItem(theme.meta.name, theme.meta.name);
      mSettingsManager->themeCreated(path);
    });
    connect(mThemeEditor, &oclero::qlementine::ThemeEditorWidget::themeLoaded, [this](const QString& path, const oclero::qlementine::Theme& theme) {
      LOG_TRACE("Theme loaded: {}", path);
      mThemeCombo->addItem(theme.meta.name, theme.meta.name);
      mSettingsManager->themeCreated(path);
    });
    mThemeEditor->setTheme(mTheme);

    editorFrame->setFixedHeight(mThemeEditor->sizeHint().height() + mTheme.borderWidth);
    editorLayout->addWidget(mThemeEditor);

    themeLayout->addWidget(editorFrame);
  }

  QVBoxLayout* layout = page->findChild<QVBoxLayout*>("ContentArea");
  layout->addWidget(editorGroup);
  layout->addWidget(themeLayout);
  layout->addStretch();

  return VoidResult();
}

VoidResult SettingsDialog::createGenerationPage()
{
  auto generation = mSettingsManager->generation();
  auto [selector, page] = addPage(tr("Generation"), "run-build", [this] { mSettingsManager->setGeneration(GenerationSettings()); });

  auto* pathRow = new QWidget(page);
  mGenerationDirEdit = new maki::StringWidget(tr("Generation output folder"), generation.generationDir, maki::WidgetAlignment::Inline(), pathRow);
  mGenerationDirEdit->addDescription(tr("\"/<plugin name>\" will be appended to this path"));

  if (generation.generationDir != GenerationSettings().generationDir)
    mGenerationDirEdit->setValue(generation.generationDir);

  mGenerationBrowseBtn = new maki::ButtonWidget("...", pathRow);
  mGenerationBrowseBtn->setToolTip(tr("Choose folder"));

  auto* rowLayout = new QHBoxLayout(pathRow);
  rowLayout->setContentsMargins(0, 0, 0, 0);
  rowLayout->setAlignment(Qt::AlignTop);
  rowLayout->addWidget(mGenerationDirEdit, 1, Qt::AlignTop);
  rowLayout->addWidget(mGenerationBrowseBtn, 0, Qt::AlignTop);

  // hook up buttons
  connect(mGenerationBrowseBtn, &maki::ButtonWidget::valueChanged, this, [this] {
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Select default generation folder"));
    if (!dir.isEmpty())
      mGenerationDirEdit->setValue(dir);
  });

  auto generalGroup = new maki::WidgetGroup(tr("General"), page);
  generalGroup->addWidget(pathRow);

  auto alignment = maki::WidgetAlignment::Inline();
  mFocusOnVerification = new maki::BooleanWidget(tr("Focus on result node after verification"), generation.focusOnVerification, alignment, page);
  mFocusOnSimulation = new maki::BooleanWidget(tr("Focus on node during simulation"), generation.focusOnSimulation, alignment, page);
  mFocusOnError = new maki::BooleanWidget(tr("Focus on node when an error occurs"), generation.focusOnError, alignment, page);
  mFocusOnMonitoring = new maki::BooleanWidget(tr("Focus on node while monitoring"), generation.focusOnMonitoring, alignment, page);

  auto focusGroup = new maki::WidgetGroup(tr("Pipeline focus settings"), page);
  focusGroup->addWidget(mFocusOnVerification);
  focusGroup->addWidget(mFocusOnSimulation);
  focusGroup->addWidget(mFocusOnError);
  focusGroup->addWidget(mFocusOnMonitoring);

  QVBoxLayout* layout = page->findChild<QVBoxLayout*>("ContentArea");
  layout->addWidget(generalGroup);
  layout->addWidget(focusGroup);
  layout->addStretch();

  return VoidResult();
}

VoidResult SettingsDialog::createPluginPages()
{
  // -----------------------------------------------------------------
  // Load Plugin settings
  mPluginSettings = mSettingsManager->plugins();
  LOG_DEBUG("Loaded from settings with {} plugins", mPluginSettings.plugins.size());

  // Add top level plugin page
  auto [topSelector, topPage] = addPage(tr("Plugins"), "plugins", [this] {
    mSettingsManager->setPlugins(PluginSettings());
    mSettingsManager->applySettings();
  });

  // -------------------------------------------------------------------------
  // Plugins table
  auto tableLayout = new maki::WidgetGroup(tr("Installed plugins"), topPage);

  auto* table = new QTableWidget(tableLayout);
  table->setColumnCount(4);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::ExtendedSelection);
  table->setHorizontalHeaderLabels({"", "Name", "Version", "Enabled"});
  table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

  table->setAlternatingRowColors(false);
  table->verticalHeader()->setVisible(false);
  table->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft);
  table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);

  // -------------------------------------------------------------------------
  // Add new plugin
  auto* buttonRow = new QHBoxLayout();

  auto* addBtn = new maki::ButtonWidget("Add", tableLayout);
  addBtn->setFixedWidth(100);
  addBtn->setIcon(QIcon(":/icons/plus.svg"));

  auto* removeBtn = new maki::ButtonWidget("Remove", tableLayout);
  removeBtn->setIcon(QIcon(":/icons/clear.svg"));
  removeBtn->setFixedWidth(100);
  removeBtn->setEnabled(false);

  connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, topPage,
          [removeBtn, table]() { removeBtn->setEnabled(table->selectionModel()->hasSelection()); });

  buttonRow->addStretch();
  buttonRow->addWidget(addBtn);
  buttonRow->addWidget(removeBtn);

  auto generalLayout = new maki::WidgetGroup(tr("Other settings"), topPage);
  mDefaultPlugin = new maki::SelectorWidget(tr("Default plugin"), maki::WidgetAlignment::Inline(), generalLayout);
  mDefaultPlugin->addDescription(tr("MAKI will set this plugin as the default on start"));
  mDefaultPlugin->addItem(Constants::EMPTY_COMBO, "");

  mMergeLogs = new maki::BooleanWidget(tr("Merge plugin logs"), mPluginSettings.showCombinedLogs, maki::WidgetAlignment::Inline(), generalLayout);
  mMergeLogs->addDescription(tr("If enabled, plugin logs will be available in the log table"));

  // -------------------------------------------------------------------------
  // Go through all the plugins and build the page
  for (const auto& plugin : mPluginSettings.plugins)
  {
    if (!plugin.registered)
    {
      LOG_DEBUG("Plugin {} is not registered", plugin.name);
      continue;
    }

    auto pluginId = plugin.name;
    auto settings = plugin.settings;

    // Add the available plugins to the combo box
    if (plugin.enabled)
      mDefaultPlugin->addItem(pluginId, pluginId);

    int newRow = table->rowCount();
    table->insertRow(newRow);

    {
      auto* container = new QWidget(table);
      auto* layout = new QHBoxLayout(container);
      layout->setContentsMargins(0, 0, 0, 0);
      layout->setAlignment(Qt::AlignCenter);

      auto* pluginIcon = new QSvgWidget(plugin.icon, table);
      pluginIcon->setFixedSize(Config::MEDIUM_BUTTON_SIZE);

      layout->addWidget(pluginIcon);
      table->setCellWidget(newRow, 0, container);
    }

    table->setItem(newRow, 1, new QTableWidgetItem(pluginId));
    table->setItem(newRow, 2, new QTableWidgetItem(plugin.version.toString()));

    {
      auto* container = new QWidget(table);
      auto* layout = new QHBoxLayout(container);
      layout->setContentsMargins(0, 0, 0, 0);
      layout->setAlignment(Qt::AlignCenter);

      auto* pluginEnabled = new QCheckBox(container);
      pluginEnabled->setChecked(plugin.enabled);
      connect(pluginEnabled, &QCheckBox::checkStateChanged, this, [this, pluginId](Qt::CheckState state) {
        if (mPluginSettings.plugins.contains(pluginId))
          mPluginSettings.plugins[pluginId].enabled = state;
      });

      layout->addWidget(pluginEnabled);
      table->setCellWidget(newRow, 3, container);
    }

    if (settings.isEmpty())
    {
      LOG_DEBUG("Plugin {} does not have any setting", plugin.name);
      continue;
    }

    auto [selector, page] = addPage(pluginId, plugin.icon, nullptr, topSelector);

    QVBoxLayout* layout = page->findChild<QVBoxLayout*>("ContentArea");
    layout->setSpacing(2);

    for (const auto& setting : settings)
    {
      bool isBoolean = false;
      bool isNumeric = false;
      if (setting.getType().isPrimitive())
      {
        if (setting.getType().primitiveKind() == koda::types::PrimitiveKind::Void)
          continue;
        if (setting.getType().primitiveKind() == koda::types::PrimitiveKind::Bool)
          isBoolean = true;
        if (koda::types::isInteger(setting.getType().primitiveKind()))
          isNumeric = true;
      }

      auto* editor = maki::ValueEditorFactory::create(setting.getLabel(), setting.getType(), setting.getValue(),
                                                      isBoolean ? maki::WidgetAlignment::Inline() : maki::WidgetAlignment::Vertical(), page);
      if (!editor)
      {
        LOG_DEBUG("Could not create editor for property '{}' of type '{}'", setting.getLabel(), setting.getType().toString());
        continue;
      }

      if (isNumeric)
      {
        auto metadata = setting.getMetadata();
        int min = std::numeric_limits<int>::min();
        int max = std::numeric_limits<int>::max();
        if (metadata.contains("min"))
          min = metadata.at("min").toInt();
        if (metadata.contains("max"))
          max = metadata.at("max").toInt();

        if (auto* intEditor = qobject_cast<maki::IntegerWidget*>(editor); intEditor)
          intEditor->setLimits(min, max);
      }

      const auto description = setting.getDescription();
      if (!description.isEmpty())
        editor->addDescription(description);

      connect(editor, &maki::InputWidget::valueChanged, this,
              [this, pluginId, editor, id = setting.getKey()] { updatePluginSetting(pluginId, id, editor->getValue()); });

      layout->addWidget(editor);
    }

    // Make sure the widgets are pushed up
    layout->addStretch();
  }

  // Make sure the combo box is updated on start
  mDefaultPlugin->setValue(mPluginSettings.defaultPlugin);

  QVBoxLayout* topPageLayout = topPage->findChild<QVBoxLayout*>("ContentArea");
  tableLayout->addWidget(table);
  tableLayout->addLayout(buttonRow);
  generalLayout->addWidget(mDefaultPlugin);
  generalLayout->addWidget(mMergeLogs);

  topPageLayout->addWidget(tableLayout);
  topPageLayout->addWidget(generalLayout);
  topPageLayout->addStretch();

  return VoidResult();
}

void SettingsDialog::saveToSettings()
{
  GeneralSettings general;
  general.language = mLanguageCombo->getValue();
  general.autosaveEnabled = mAutosaveEnabled->getValue();
  general.enableDebugLogs = mEnableDebugLogs->getValue();
  general.recentHistorySize = mRecentHistorySize->getValue();
  general.maximumLogHistory = mLogHistorySize->getValue();
  general.showLogFile = mShowLogFile->getValue();
  general.showLogLine = mShowLogLine->getValue();
  general.persistentNotifications = mPersistentNotifications->getValue();
  general.notificationFadeTime = mNotificationFadeTime->getValue();
  general.showWelcomeMessage = mShowWelcomeMessage->getValue();
  general.showTourOnStart = mShowTourOnStart->getValue();
  general.restoreLastSession = mRestoreLastSession->getValue();
  general.autosaveIntervalMinutes = mAutosaveMinutes->getValue();
  general.confirmOnCloseWithExecution = mConfirmOnClose->getValue();
  // The dialog should not mess with the recent files
  general.recentFiles = mSettingsManager->general().recentFiles;

  AppearanceSettings appearance;
  appearance.theme = mThemeCombo->getValue();
  appearance.themeVars = mTheme;
  appearance.uiScalePercent = mUiScale->getValue();
  appearance.showCanvasGrid = mShowGrid->getValue();
  appearance.startLogFilterExpanded = mStartLogTableFilters->getValue();
  appearance.nativeMenuBar = mNativeMenuBar->getValue();
  appearance.nodeCornerRadius = mNodeCornerRadius->getValue();
  appearance.numberOfColumns = mNumberOfColumns->getValue();
  appearance.numberOfColumnsTask = mNumberOfTaskColumns->getValue();
  appearance.edgeShape = mTransitionShape->getData().toInt();

  GenerationSettings generation;
  generation.generationDir = mGenerationDirEdit->getValue();
  generation.focusOnVerification = mFocusOnVerification->getValue();
  generation.focusOnSimulation = mFocusOnSimulation->getValue();
  generation.focusOnError = mFocusOnError->getValue();
  generation.focusOnMonitoring = mFocusOnMonitoring->getValue();

  mPluginSettings.defaultPlugin = mDefaultPlugin->getValue();
  mPluginSettings.showCombinedLogs = mMergeLogs->getValue();

  mSettingsManager->setGeneral(general);
  mSettingsManager->setAppearance(appearance);
  mSettingsManager->setGeneration(generation);
  mSettingsManager->setPlugins(mPluginSettings);
  mSettingsManager->applySettings();
}

void SettingsDialog::apply()
{
  saveToSettings();
}

void SettingsDialog::updatePluginSetting(const QString& pluginId, const QString& key, const maki::Value& value)
{
  LOG_DEBUG("Updating plugin {} with {}", pluginId, key);
  for (auto& plugin : mPluginSettings.plugins)
  {
    if (plugin.name != pluginId)
      continue;

    for (auto& set : plugin.settings)
      if (set.getKey() == key)
      {
        set.setValue(value);
        return;
      }
  }

  LOG_DEBUG("Could not find it");
}
