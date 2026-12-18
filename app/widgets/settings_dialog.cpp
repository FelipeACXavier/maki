#include "settings_dialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMessageBox>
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
#include <limits>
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
                               PluginSettingsStore& pluginSettings, PluginStatusStore& pluginStatus, QWidget* parent)
    : BaseDialog(title, 0.5, 0.6, parent)
    , mSettingsManager(manager)
    , mLanguageManager(languageManager)
    , mPluginSettingsStore(pluginSettings)
    , mPluginStatusStore(pluginStatus)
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

  // Opening the dialog must not persist anything.
  if (mPageSelector->topLevelItemCount() > 0)
    mPageSelector->setCurrentItem(mPageSelector->topLevelItem(0));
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

  const auto iconPath = QFileInfo(iconName).isAbsolute() ? iconName : iconPathFromTheme(iconName);
  const auto icon = QIcon(iconPath);

  // We use an svg widget here so we can show the icon colours
  auto* titleIcon = new QSvgWidget(iconPath, page);
  titleIcon->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
  auto* title = new oclero::qlementine::Label(pageName, page);
  title->setRole(oclero::qlementine::TextRole::H3);

  auto* resetButton = new QPushButton(page);
  resetButton->setText(" " + tr("Reset"));
  resetButton->setToolTip(tr("Reset settings for this page"));
  resetButton->setIcon(QIcon(":/icons/reset.svg"));

  if (resetCallback)
    connect(resetButton, &QPushButton::pressed, this, std::move(resetCallback));
  else
    resetButton->hide();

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

    mLanguageCombo->setValue(defaultSettings.language);
    mShowWelcomeMessage->setValue(defaultSettings.showWelcomeMessage);
    mShowTourOnStart->setValue(defaultSettings.showTourOnStart);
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
  auto [selector, page] = addPage(tr("Generation"), "run-build", [this] {
    const GenerationSettings defaults;
    mGenerationDirEdit->setValue(defaults.generationDir);
    mFocusOnVerification->setValue(defaults.focusOnVerification);
    mFocusOnSimulation->setValue(defaults.focusOnSimulation);
    mFocusOnError->setValue(defaults.focusOnError);
    mFocusOnMonitoring->setValue(defaults.focusOnMonitoring);
  });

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
  auto [topSelector, topPage] = addPage(tr("Plugins"), "plugins", nullptr);
  auto* tableGroup = new maki::WidgetGroup(tr("Discovered plugins"), topPage);
  auto* table = new QTableWidget(tableGroup);
  table->setColumnCount(4);
  table->setHorizontalHeaderLabels({"", tr("Name"), tr("Version"), tr("Enabled on startup")});
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->verticalHeader()->hide();
  table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);

  // Discovered metadata is available even when no shared library has been loaded.
  for (const auto& plugin : mPluginSettingsStore.entries())
  {
    const auto pluginId = plugin.id;
    const int row = table->rowCount();
    table->insertRow(row);
    auto* icon = new QTableWidgetItem();
    icon->setIcon(QIcon(plugin.iconPath));
    table->setItem(row, 0, icon);
    auto* name = new QTableWidgetItem(plugin.name);
    name->setToolTip(plugin.id);
    table->setItem(row, 1, name);
    table->setItem(row, 2, new QTableWidgetItem(plugin.version));

    auto* container = new QWidget(table);
    auto* rowLayout = new QHBoxLayout(container);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setAlignment(Qt::AlignCenter);
    auto* enabled = new QCheckBox(container);
    enabled->setChecked(mPluginStatusStore.isEnabled(pluginId));
    connect(enabled, &QCheckBox::toggled, this, [this, pluginId](bool checked) {
      if (checked == mPluginStatusStore.isEnabled(pluginId))
        mStatusDrafts.remove(pluginId);
      else
        mStatusDrafts[pluginId] = checked;
    });
    rowLayout->addWidget(enabled);
    table->setCellWidget(row, 3, container);

    // Schemas exist only after loading a plugin. Do not invent schemas for disabled plugins.
    if (!plugin.hasDefinitions)
    {
      name->setToolTip(plugin.id + "\n" + tr("Settings unavailable until the plugin has been loaded."));
      continue;
    }
    if (plugin.settings.isEmpty())
      continue;

    // Keep host-created editors and default values for this page's Reset button.
    struct EditorDefault
    {
      maki::InputWidget* editor;
      QString key;
      maki::Value value;
    };

    auto editors = std::make_shared<QVector<EditorDefault>>();
    auto [selector, page] = addPage(
      plugin.name, plugin.iconPath,
      [this, pluginId, editors] {
        for (const auto& item : *editors)
        {
          item.editor->setValue(item.value);
          mPluginDrafts[pluginId][item.key] = item.value;  // Remove even a redundant saved override.
        }
      },
      topSelector);
    auto* content = page->findChild<QVBoxLayout*>("ContentArea");
    content->setSpacing(2);
    for (const auto& setting : plugin.settings)
    {
      bool isBoolean = false;
      bool isNumeric = false;
      if (setting.getType().isPrimitive())
      {
        const auto primitive = setting.getType().primitiveKind();
        if (primitive == koda::types::PrimitiveKind::Void)
          continue;
        isBoolean = primitive == koda::types::PrimitiveKind::Bool;
        isNumeric = koda::types::isInteger(primitive);
      }
      auto* editor = maki::ValueEditorFactory::create(setting.getLabel(), setting.getType(), setting.getValue(),
                                                      isBoolean ? maki::WidgetAlignment::Inline() : maki::WidgetAlignment::Vertical(), page);
      if (!editor)
      {
        LOG_WARNING("No editor for {} / {}", pluginId, setting.getKey());
        continue;
      }
      if (isNumeric)
      {
        const auto metadata = setting.getMetadata();
        const int min = metadata.contains("min") ? metadata.at("min").toInt() : std::numeric_limits<int>::min();
        const int max = metadata.contains("max") ? metadata.at("max").toInt() : std::numeric_limits<int>::max();
        if (auto* intEditor = qobject_cast<maki::IntegerWidget*>(editor))
          intEditor->setLimits(min, max);
      }
      if (!setting.getDescription().isEmpty())
        editor->addDescription(setting.getDescription());
      connect(editor, &maki::InputWidget::valueChanged, this,
              [this, pluginId, editor, key = setting.getKey()] { updatePluginSetting(pluginId, key, editor->getValue()); });
      editors->append(EditorDefault{editor, setting.getKey(), setting.getDefaultValue()});
      content->addWidget(editor);
    }
    content->addStretch();
  }

  tableGroup->addWidget(table);
  auto* hint = new QLabel(tr("Disabled plugins keep their saved settings. If a plugin is busy, the requested change can be retried later."), topPage);
  hint->setWordWrap(true);

  auto* generalGroup = new maki::WidgetGroup(tr("Other settings"), topPage);
  // This is an application preference, not a setting belonging to any plugin.
  mMergeLogs = new maki::BooleanWidget(tr("Merge plugin logs"), mSettingsManager->general().showCombinedLogs, maki::WidgetAlignment::Inline(), generalGroup);
  generalGroup->addWidget(mMergeLogs);
  auto* topContent = topPage->findChild<QVBoxLayout*>("ContentArea");
  topContent->addWidget(tableGroup);
  topContent->addWidget(hint);
  topContent->addWidget(generalGroup);
  topContent->addStretch();
  return VoidResult();
}

VoidResult SettingsDialog::saveToSettings()
{
  GeneralSettings general = mSettingsManager->general();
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

  AppearanceSettings appearance = mSettingsManager->appearance();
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

  GenerationSettings generation = mSettingsManager->generation();
  generation.generationDir = mGenerationDirEdit->getValue();
  generation.focusOnVerification = mFocusOnVerification->getValue();
  generation.focusOnSimulation = mFocusOnSimulation->getValue();
  generation.focusOnError = mFocusOnError->getValue();
  generation.focusOnMonitoring = mFocusOnMonitoring->getValue();

  general.showCombinedLogs = mMergeLogs->getValue();

  // Validate ALL plugin edits before writing any file.
  for (auto it = mPluginDrafts.cbegin(); it != mPluginDrafts.cend(); ++it)
    RETURN_ON_FAILURE(mPluginSettingsStore.validateValues(it.key(), it.value()));

  // Commit only changed values. A per-plugin file is atomic, but the whole
  // dialog is not a transaction spanning multiple files. Keep unsaved drafts on error.
  for (auto it = mPluginDrafts.begin(); it != mPluginDrafts.end();)
  {
    const auto pluginId = it.key();
    RETURN_ON_FAILURE(mPluginSettingsStore.saveValues(pluginId, it.value()));
    it = mPluginDrafts.erase(it);
    emit pluginSettingsSaved(pluginId);  // Apply only after persistence succeeds.
  }

  for (auto it = mStatusDrafts.begin(); it != mStatusDrafts.end();)
  {
    const auto pluginId = it.key();
    RETURN_ON_FAILURE(mPluginStatusStore.setEnabled(pluginId, it.value()));
    it = mStatusDrafts.erase(it);
    emit pluginEnablementSaved(pluginId);
  }

  mSettingsManager->setGeneral(general);
  mSettingsManager->setAppearance(appearance);
  mSettingsManager->setGeneration(generation);
  return mSettingsManager->applySettings();
}

void SettingsDialog::apply()
{
  auto saved = saveToSettings();
  if (!saved)
    QMessageBox::warning(this, tr("Settings not fully saved"), QString::fromStdString(saved.ErrorMessage()));
}

void SettingsDialog::updatePluginSetting(const QString& pluginId, const QString& key, const maki::Value& value)
{
  // Never update a live plugin or QSettings from an editor's signal.
  const auto current = mPluginSettingsStore.getPluginSettings(pluginId);
  for (const auto& field : current)
  {
    if (field.getKey() != key)
      continue;
    if (field.getValue() == value)
    {
      if (auto draft = mPluginDrafts.find(pluginId); draft != mPluginDrafts.end())
      {
        draft->erase(key);
        if (draft->empty())
          mPluginDrafts.erase(draft);
      }
    }
    else
      mPluginDrafts[pluginId][key] = value;
    return;
  }
}
