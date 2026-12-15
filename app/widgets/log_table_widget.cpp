#include "log_table_widget.h"

#include <QApplication>
#include <QClipboard>
#include <QMenu>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QSet>
#include <oclero/qlementine.hpp>
#include <oclero/qlementine/widgets/NotificationBadge.hpp>

#include "app_configs.h"
#include "clickable_icon.h"
#include "expanding_widget.h"
#include "macros.h"
#include "style_helpers.h"

class CenterIconDelegate : public QStyledItemDelegate
{
public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
  {
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);

    opt.text.clear();
    opt.icon = QIcon();
    opt.features &= ~QStyleOptionViewItem::HasDisplay;
    opt.features &= ~QStyleOptionViewItem::HasDecoration;

    opt.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

    const auto icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
    if (icon.isNull())
      return;

    const QSize iconSize = opt.decorationSize.isValid() ? opt.decorationSize : Config::SMALL_BUTTON_SIZE;
    const QRect iconRect = QStyle::alignedRect(opt.direction, Qt::AlignCenter, iconSize, option.rect);

    icon.paint(painter, iconRect, Qt::AlignCenter);
  }
};

LogTableWidget::LogTableWidget(QWidget* parent)
    : QWidget(parent)
{
  mModel = new LogTableModel(this);

  mProxy = new LogFilterProxyModel(this);
  mProxy->setSourceModel(mModel);

  mHighlightDelegate = new LogHighlightDelegate(this);

  mLevelFilter = new DropDownButton(this);
  mLevelFilter->setObjectName("LogLevelFilter");
  mLevelFilter->setFixedWidth(100 + Config::CONTENT_PADDING);
  addEnableAllOption(tr("Filter"), mLevelFilter);

  mSourceFilter = new DropDownButton(this);
  mSourceFilter->setObjectName("SourceFilter");
  mSourceFilter->setFixedWidth(110 + Config::CONTENT_PADDING);
  addEnableAllOption(tr("Sources"), mSourceFilter);

  mTable = new QTableView(this);
  mTable->setModel(mProxy);
  mTable->setItemDelegate(mHighlightDelegate);
  mTable->setItemDelegateForColumn(LogTableModel::LevelColumn, new CenterIconDelegate(mTable));

  mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  mTable->setSelectionMode(QAbstractItemView::SingleSelection);
  mTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  mTable->setSortingEnabled(false);
  mTable->verticalHeader()->setVisible(false);
  mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  mTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
  mTable->setContextMenuPolicy(Qt::CustomContextMenu);

  mTable->horizontalHeader()->setSectionResizeMode(LogTableModel::LevelColumn, QHeaderView::Fixed);
  mTable->horizontalHeader()->setSectionResizeMode(LogTableModel::TimeColumn, QHeaderView::ResizeToContents);
  mTable->horizontalHeader()->setSectionResizeMode(LogTableModel::SourceColumn, QHeaderView::Fixed);
  mTable->horizontalHeader()->setSectionResizeMode(LogTableModel::FileColumn, QHeaderView::Fixed);
  mTable->horizontalHeader()->setSectionResizeMode(LogTableModel::LineColumn, QHeaderView::Fixed);
  mTable->horizontalHeader()->setSectionResizeMode(LogTableModel::MessageColumn, QHeaderView::Stretch);

  mTable->setColumnWidth(LogTableModel::LevelColumn, 30);
  mTable->setColumnWidth(LogTableModel::SourceColumn, 80);
  mTable->setColumnWidth(LogTableModel::FileColumn, 160);
  mTable->setColumnWidth(LogTableModel::LineColumn, 60);
  mTable->setTextElideMode(Qt::ElideRight);
  mTable->setWordWrap(true);
  mTable->setMouseTracking(true);
  mTable->viewport()->setMouseTracking(true);
  mTable->viewport()->installEventFilter(this);

  // Save the height
  mDefaultRowHeight = mTable->verticalHeader()->defaultSectionSize();

  ClickableIcon* previousButton = new ClickableIcon(QIcon(":/icons/arrow-up.svg"), Config::SMALL_BUTTON_SIZE, this);
  previousButton->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
  previousButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

  ClickableIcon* nextButton = new ClickableIcon(QIcon(":/icons/arrow-down.svg"), Config::SMALL_BUTTON_SIZE, this);
  nextButton->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
  nextButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

  auto* latestButton = new ClickableIcon(QIcon(":/icons/scroll-down.svg"), Config::SMALL_BUTTON_SIZE, this);
  latestButton->setFixedSize(Config::MEDIUM_BUTTON_SIZE);
  latestButton->setToolTip(tr("Jump to latest log"));

  mLogBadge = new oclero::qlementine::NotificationBadge(latestButton);
  mLogBadge->setPadding(QMargins(3, 1, 3, 1));

  // Do not intercept clicks intended for the button.
  mLogBadge->setAttribute(Qt::WA_TransparentForMouseEvents);
  mLogBadge->hide();

  mSearchBox = new ExpandingWidget(ExpandingWidget::Direction::Right, this);
  mSearchBox->setButtonIcon(QIcon(":/icons/search.svg"));
  mSearchBox->setButtonTooltip(tr("Search logs"));
  mSearchBox->setExpandedSize(400);

  mSearchCounterLabel = new QLabel("", mSearchBox);
  mSearchCounterLabel->setFocusPolicy(Qt::NoFocus);
  mSearchCounterLabel->setMinimumWidth(60);

  mSearchField = new QLineEdit(mSearchBox);
  mSearchField->setObjectName("SearchField");
  mSearchField->setPlaceholderText(tr("Find"));
  mSearchField->installEventFilter(this);

  mSearchBox->addCollapsableWidget(mSearchField);
  mSearchBox->addCollapsableWidget(previousButton);
  mSearchBox->addCollapsableWidget(nextButton);
  mSearchBox->addCollapsableWidget(mSearchCounterLabel);

  mFilterBox = new ExpandingWidget(ExpandingWidget::Direction::Left, this);
  mFilterBox->setButtonIcon(QIcon(":/icons/filter.svg"));
  mFilterBox->setButtonTooltip(tr("Filter logs"));
  mFilterBox->setExpandedSize(400);

  mFileFilter = new QLineEdit(this);
  mFileFilter->setPlaceholderText(tr("Filter file"));
  mFileFilter->installEventFilter(this);

  mFilterBox->addCollapsableWidget(mFileFilter);
  mFilterBox->addCollapsableWidget(mLevelFilter);
  mFilterBox->addCollapsableWidget(mSourceFilter);

  auto* filterLayout = new QHBoxLayout();
  filterLayout->setSpacing(0);
  filterLayout->addWidget(mSearchBox);
  filterLayout->addStretch();
  filterLayout->addWidget(mFilterBox);
  filterLayout->addWidget(latestButton);

  auto* mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(5);
  mainLayout->addLayout(filterLayout);
  mainLayout->addWidget(mTable);

  connect(latestButton, &ClickableIcon::clicked, this, [this] { mTable->scrollToBottom(); });

  // connect(mSourceFilter, &QComboBox::currentTextChanged, mProxy, &LogFilterProxyModel::setSourceFilter);
  connect(mFileFilter, &QLineEdit::textChanged, mProxy, &LogFilterProxyModel::setFileFilter);
  connect(mSearchField, &QLineEdit::textChanged, this, &LogTableWidget::setSearchText);
  connect(previousButton, &ClickableIcon::clicked, this, &LogTableWidget::previousSearchMatch);
  connect(nextButton, &ClickableIcon::clicked, this, &LogTableWidget::nextSearchMatch);

  connect(mSearchBox, &ExpandingWidget::areaExpanded, [this](ClickableIcon* button) { onAreaExpanded(button, mSearchField); });
  connect(mSearchBox, &ExpandingWidget::areaCollapsed, [this](ClickableIcon* button) { onAreaCollapsed(button, mSearchField, ":/icons/search.svg"); });
  connect(mFilterBox, &ExpandingWidget::areaExpanded, [this](ClickableIcon* button) { onAreaExpanded(button, mFileFilter); });
  connect(mFilterBox, &ExpandingWidget::areaCollapsed, [this](ClickableIcon* button) { onAreaCollapsed(button, mFileFilter, ":/icons/filter.svg"); });

  connect(mTable, &QTableView::customContextMenuRequested, this, &LogTableWidget::showContextMenu);
  connect(mTable, &QTableView::clicked, this, &LogTableWidget::onClicked);
  connect(mHighlightDelegate, &LogHighlightDelegate::nodeIdClicked, this, &LogTableWidget::nodeIdClicked);
  // Reset the badge when the user manually scrolls to the bottom.
  connect(mTable->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
    if (!mAppendingLog && value == mTable->verticalScrollBar()->maximum())
      resetUnreadLogs();
  });

  connect(mProxy, &QAbstractItemModel::layoutChanged, mHighlightDelegate, &LogHighlightDelegate::clearExpandedRows);

  onSettingsChanged(GeneralSettings{});
  updateFilterText(mLevelFilter, tr("Levels"));
  updateFilterText(mSourceFilter, tr("Sources"));
}

void LogTableWidget::onSettingsChanged(const GeneralSettings& settings)
{
  mMaximumRows = settings.maximumLogHistory;

  if (mTable)
  {
    mTable->setColumnHidden(LogTableModel::FileColumn, !settings.showLogFile);
    mTable->setColumnHidden(LogTableModel::LineColumn, !settings.showLogLine);
  }

  if (!mLevelFilter)
    return;

  // No need to update the filter if the level didnt change
  if (logging::gMinLogLevel == mCurrentLevel)
    return;

  mCurrentLevel = logging::gMinLogLevel;

  QMap<QString, bool> currentStates;
  for (const auto& action : mLevelFilter->checkableActions())
    currentStates[action->text()] = action->isChecked();

  mLevelFilter->reset();
  addEnableAllOption(tr("Levels"), mLevelFilter);
  for (int value = static_cast<int>(logging::LogLevel::Error); value <= static_cast<int>(logging::gMinLogLevel); ++value)
  {
    const auto level = static_cast<logging::LogLevel>(value);
    const auto name = mModel->toString(level);
    const auto currentState = currentStates.find(name);
    auto* action = mLevelFilter->addAction(name);
    action->setCheckable(true);
    action->setChecked(currentState == currentStates.end() || currentState.value());
    action->setData(value);

    connect(action, &QAction::toggled, this, [this, action](bool enabled) {
      const auto level = static_cast<logging::LogLevel>(action->data().toInt());
      mProxy->setLevelEnabled(level, enabled);
      updateFilterText(mLevelFilter, tr("Levels"));
    });

    mProxy->setLevelEnabled(level, action->isChecked());
  }
}

void LogTableWidget::updateFilterText(DropDownButton* button, const QString& base)
{
  const auto actions = button->checkableActions();
  auto* enableAll = button->getAction(tr("Enable all"));

  int checkedCount = maki::countIf<int>(actions, [](const auto& action) { return action->isChecked(); });
  if (checkedCount == actions.size())
  {
    button->setText(tr("All") + " " + base);
    if (enableAll)
      enableAll->setEnabled(false);
  }
  else if (checkedCount == 0)
  {
    button->setText(tr("No") + " " + base);
    if (enableAll)
      enableAll->setEnabled(true);
  }
  else
  {
    button->setText(tr("%2 ").arg(checkedCount) + base);
    if (enableAll)
      enableAll->setEnabled(true);
  }
}

void LogTableWidget::onAreaExpanded(ClickableIcon* button, QLineEdit* lineEdit)
{
  if (lineEdit)
  {
    lineEdit->setFocus();
    lineEdit->selectAll();
  }

  if (button)
    button->setIcon(QIcon(":/icons/circle-close.svg"));
}

void LogTableWidget::onAreaCollapsed(ClickableIcon* button, QLineEdit* lineEdit, const QString& iconName)
{
  if (lineEdit)
  {
    lineEdit->clearFocus();
    lineEdit->clear();
  }

  if (button)
    button->setIcon(QIcon(iconName));

  mTable->setFocus();
}

void LogTableWidget::showAll()
{
  LOG_INFO("Showing all filters");
  mSearchBox->expandArea();
  mFilterBox->expandArea();
}

void LogTableWidget::onClicked(const QModelIndex& index)
{
  if (!index.isValid())
    return;

  // The delegate already handled this click as a node-navigation link.
  if (mHighlightDelegate->takeNodeLinkClick())
    return;

  const int clickedRow = index.row();

  if (const auto* qlementinestyle = oclero::qlementine::appStyle())
  {
    const auto theme = qlementinestyle->theme();
    const auto hSpace = theme.spacing - theme.borderWidth;
    const auto vSpace = qCeil(theme.spacing / 2);
    mHighlightDelegate->updatePadding(hSpace, vSpace);
  }

  // Click expanded row again: collapse it
  if (mHighlightDelegate->containExpandedRow(clickedRow))
  {
    mHighlightDelegate->removeExpandedRow(clickedRow);

    mTable->resizeRowToContents(clickedRow);
    mTable->setRowHeight(clickedRow, mDefaultRowHeight);
    return;
  }

  // Do nothing if the message already fits
  if (!isMessageElided(clickedRow))
    return;

  // Expand clicked row
  mHighlightDelegate->addExpandedRow(clickedRow);
  mTable->resizeRowToContents(clickedRow);
}

void LogTableWidget::append(logging::LogLevel level, const QString& source, const QString& file, const uint32_t line, const QString& message)
{
  // Check before modifying the model!
  const auto* scrollBar = mTable->verticalScrollBar();
  const bool followLogs = scrollBar->value() == scrollBar->maximum();

  // Prevent model-induced scrollbar movements from
  // accidentally resetting the notification counter.
  QScopedValueRollback<bool> appending(mAppendingLog, true);
  static const QRegularExpression ansiRegex(R"(\x1B\[[0-?]*[ -/]*[@-~])");

  QString cleaned = message;
  cleaned.remove(ansiRegex);
  cleaned = cleaned.simplified();

  mModel->append(level, source, file, line, cleaned);

  if (mModel->rowCount() > mMaximumRows)
    mModel->removeRow(0);

  if (!mSources.contains(source))
  {
    auto* action = mSourceFilter->addAction(source);
    action->setCheckable(true);
    action->setChecked(true);
    action->setData(source);

    connect(action, &QAction::toggled, this, [this, source](bool enabled) {
      mProxy->setSourceEnabled(source, enabled);
      updateFilterText(mSourceFilter, tr("Sources"));
    });

    mProxy->setSourceEnabled(source, true);
    mSources.insert(source);
  }

  const QModelIndex lastSourceIndex = mModel->index(mModel->rowCount() - 1, 0);
  const QModelIndex lastProxyIndex = mProxy->mapFromSource(lastSourceIndex);

  // Do not count messages hidden by the current filters.
  if (!lastProxyIndex.isValid())
    return;

  // Only follow incoming visible logs when already at the bottom.
  if (followLogs)
  {
    mTable->scrollToBottom();
    resetUnreadLogs();
  }
  else
  {
    ++mUnreadLogs;
    updateLogBadge();
  }
}

void LogTableWidget::append(logging::LogLevel level, const std::string& source, const std::string& file, const uint32_t line, const std::string& message)
{
  append(level, QString::fromStdString(source), QString::fromStdString(file), line, QString::fromStdString(message));
}

void LogTableWidget::clear()
{
  mModel->clear();
  resetUnreadLogs();
}

void LogTableWidget::search()
{
  mSearchBox->expandArea();
}

void LogTableWidget::setSearchText(const QString& text)
{
  mSearchText = text;
  mHighlightDelegate->setSearchText(text);

  rebuildSearchMatches();

  if (!mSearchMatches.isEmpty())
  {
    mCurrentSearchMatch = 0;
    focusCurrentSearchMatch();
  }
  else
  {
    mCurrentSearchMatch = -1;
  }

  updateSearchCounter();
  mTable->viewport()->update();
}

void LogTableWidget::nextSearchMatch()
{
  if (mSearchMatches.isEmpty())
    return;

  mCurrentSearchMatch = (mCurrentSearchMatch + 1) % mSearchMatches.size();

  updateSearchCounter();
  focusCurrentSearchMatch();
}

void LogTableWidget::previousSearchMatch()
{
  if (mSearchMatches.isEmpty())
    return;

  mCurrentSearchMatch = (mCurrentSearchMatch - 1 + mSearchMatches.size()) % mSearchMatches.size();

  updateSearchCounter();
  focusCurrentSearchMatch();
}

void LogTableWidget::rebuildSearchMatches()
{
  mSearchMatches.clear();

  if (mSearchText.isEmpty())
    return;

  for (int row = 0; row < mProxy->rowCount(); ++row)
  {
    for (int col = 0; col < mProxy->columnCount(); ++col)
    {
      const QModelIndex index = mProxy->index(row, col);
      const QString text = index.data(Qt::DisplayRole).toString();

      if (text.contains(mSearchText, Qt::CaseInsensitive))
        mSearchMatches.push_back(index);
    }
  }

  updateSearchCounter();
}

void LogTableWidget::focusCurrentSearchMatch()
{
  if (mCurrentSearchMatch < 0 || mCurrentSearchMatch >= mSearchMatches.size())
    return;

  const QModelIndex index = mSearchMatches[mCurrentSearchMatch];

  mTable->selectionModel()->clearSelection();
  mTable->selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);

  mTable->setCurrentIndex(index);
  mTable->scrollTo(index, QAbstractItemView::PositionAtCenter);
}

void LogTableWidget::updateSearchCounter()
{
  if (mSearchMatches.isEmpty())
  {
    mSearchCounterLabel->setText(mSearchText.isEmpty() ? "" : "0/0");
    return;
  }

  mSearchCounterLabel->setText(QString("%1/%2").arg(mCurrentSearchMatch + 1).arg(mSearchMatches.size()));
}

void LogTableWidget::showContextMenu(const QPoint& pos)
{
  QMenu contextMenu(this);
  contextMenu.setFixedWidth(Config::MENU_WIDTH);
  contextMenu.addAction(iconFromTheme("edit-copy"), "Copy selected rows", this, [this]() { copySelectedRows(); });
  contextMenu.addAction(iconFromTheme("mail-message-new"), "Copy messages", this, [this]() { copySelectedColumn(LogTableModel::MessageColumn); });
  contextMenu.addAction(iconFromTheme("text-x-generic"), "Copy sources", this, [this]() { copySelectedColumn(LogTableModel::FileColumn); });
  contextMenu.addAction(iconFromTheme("edit-copy"), "Copy sources and messages", this,
                        [this]() { copySelectedColumns({LogTableModel::FileColumn, LogTableModel::MessageColumn}); });

  contextMenu.exec(mTable->viewport()->mapToGlobal(pos));
}

void LogTableWidget::copySelectedRows() const
{
  copySelectedColumns({LogTableModel::TimeColumn, LogTableModel::LevelColumn, LogTableModel::SourceColumn, LogTableModel::FileColumn, LogTableModel::LineColumn,
                       LogTableModel::MessageColumn});
}

void LogTableWidget::copySelectedColumn(int column) const
{
  copySelectedColumns({column});
}

void LogTableWidget::copySelectedColumns(std::initializer_list<int> columns) const
{
  const auto rows = maki::sortedRows(mTable, false);
  if (rows.empty())
    return;

  QStringList lines;

  for (int row : rows)
  {
    QStringList parts;

    for (int column : columns)
      parts << mProxy->index(row, column).data(Qt::DisplayRole).toString();

    lines << parts.join('\t');
  }

  QApplication::clipboard()->setText(lines.join('\n'));
}

bool LogTableWidget::isMessageElided(int proxyRow) const
{
  const QModelIndex index = mProxy->index(proxyRow, LogTableModel::MessageColumn);

  if (!index.isValid())
    return false;

  const QString text = index.data(Qt::DisplayRole).toString();
  if (text.contains("\n"))
    return true;

  const int columnWidth = mTable->columnWidth(LogTableModel::MessageColumn);

  QStyleOptionViewItem opt;
  opt.initFrom(mTable);
  opt.font = mTable->font();

  const int availableWidth = columnWidth - 12;
  const QString elided = mTable->fontMetrics().elidedText(text, Qt::ElideRight, availableWidth);

  return elided != text;
}

bool LogTableWidget::eventFilter(QObject* watched, QEvent* event)
{
  if (mTable && watched == mTable->viewport() && (event->type() == QEvent::Leave || event->type() == QEvent::MouseMove))
    mTable->viewport()->unsetCursor();

  if (watched == mSearchField && event->type() == QEvent::KeyPress)
  {
    auto* keyEvent = static_cast<QKeyEvent*>(event);

    if (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)
    {
      if (keyEvent->modifiers() & Qt::ShiftModifier)
        previousSearchMatch();
      else
        nextSearchMatch();

      return true;
    }

    if (keyEvent->key() == Qt::Key_Escape)
    {
      mSearchBox->collapseArea();
      return true;
    }
  }

  if (watched == mFileFilter && event->type() == QEvent::KeyPress)
  {
    auto* keyEvent = static_cast<QKeyEvent*>(event);
    if (keyEvent->key() == Qt::Key_Escape)
    {
      mFilterBox->collapseArea();
      return true;
    }
  }

  return QWidget::eventFilter(watched, event);
}

void LogTableWidget::addEnableAllOption(const QString& buttonName, DropDownButton* button)
{
  if (!button)
    return;

  auto* enableAllLevels = button->addAction(tr("Enable all"));
  enableAllLevels->setCheckable(false);
  connect(enableAllLevels, &QAction::triggered, this, [this, buttonName, button]() {
    if (!button)
      return;

    for (auto* action : button->checkableActions())
      action->setChecked(true);

    updateFilterText(button, buttonName);
  });

  button->addSeparator();
}

void LogTableWidget::updateLogBadge()
{
  if (!mLogBadge)
    return;

  if (mUnreadLogs == 0)
  {
    mLogBadge->hide();
    return;
  }

  mLogBadge->setText(mUnreadLogs > 99 ? QStringLiteral("99+") : QString::number(mUnreadLogs));

  // Explicitly respect the badge's preferred dimensions.
  mLogBadge->resize(mLogBadge->sizeHint());

  // Position in the upper-right corner of the icon.
  auto* parent = mLogBadge->parentWidget();

  mLogBadge->move(qMax(0, parent->width() - mLogBadge->width()), 0);

  mLogBadge->show();
  mLogBadge->raise();
}

void LogTableWidget::resetUnreadLogs()
{
  mUnreadLogs = 0;
  updateLogBadge();
}
