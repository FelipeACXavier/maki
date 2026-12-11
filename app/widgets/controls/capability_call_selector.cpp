#include "capability_call_selector.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <oclero/qlementine.hpp>
#include <oclero/qlementine/widgets/Label.hpp>

#include "app_configs.h"
#include "canvas/elements/node.h"
#include "config_table.h"
#include "document/node_info.h"
#include "document/save_info.h"
#include "keys.h"
#include "macros.h"
#include "type_registry.h"
#include "widgets/controls/canvas_control_widget.h"
#include "widgets/frame.h"
#include "widgets/library_container.h"
#include "widgets/library_scene.h"
#include "widgets/section.h"
#include "widgets/widget_factory.h"

// ============================================================================
// CapabilityCallSelector
// ============================================================================

CapabilityCallSelector* CapabilityCallSelector::create(const QString& nodeId, QWidget* parent)
{
  return new CapabilityCallSelector(nodeId, parent);
}

CapabilityCallSelector::CapabilityCallSelector(const QString& nodeId, QWidget* parent)
    : maki::ControlWidget(parent)
    , mNodeId(nodeId)
{
  setFocusPolicy(Qt::StrongFocus);

  auto* qlementineStyle = oclero::qlementine::appStyle();
  const auto theme = qlementineStyle->theme();

  auto* vlayout = new QVBoxLayout(this);
  vlayout->setContentsMargins(theme.spacing, theme.spacing, theme.spacing, theme.spacing);
  vlayout->setSpacing(theme.spacing);

  setMinimumWidth(400);
  setMinimumHeight(400);

  // All steps live in the same stacked widget.
  mStack = new QStackedWidget(this);
  vlayout->addWidget(mStack);

  // --------------------------------------------------------------------------
  // Page 0: Capability selection
  // --------------------------------------------------------------------------
  {
    auto* capabilityPage = new QWidget(mStack);
    auto* capabilityLayout = new QVBoxLayout(capabilityPage);
    capabilityLayout->setContentsMargins(Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING);
    capabilityLayout->setSpacing(theme.spacing);

    auto* search = new maki::SearchWidget(tr("Filter capabilities"), capabilityPage);
    connect(search, &maki::SearchWidget::valueChanged, this, [this](const QString& query) {
      // Search only the libraries on the capability page.
      for (const auto& section : mStack->widget(0)->findChildren<SectionWidget*>())
        if (auto* library = qobject_cast<LibraryContainer*>(section->content()))
          section->setExpanded(library->filterNodes(query));
    });

    capabilityLayout->addWidget(search);

    mContent = new StyledFrame();
    mContent->setBackgroundRole(StyledFrame::BackgroundRole::Base);
    mContent->setBorderRole(StyledFrame::BorderRole::Mid);
    mContent->setRadius(theme.borderRadius);
    mContent->setBorderWidth(theme.borderWidth);

    auto* contentLayout = new QVBoxLayout(mContent);
    contentLayout->setContentsMargins(Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING);

    auto* scrollArea = new QScrollArea(capabilityPage);
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->setWidget(mContent);

    capabilityLayout->addWidget(scrollArea);

    mStack->addWidget(capabilityPage);
    setFocusProxy(search);
  }
  // --------------------------------------------------------------------------
  // Page 1: Event selection
  // --------------------------------------------------------------------------
  {
    auto* eventPage = new QWidget(mStack);
    auto* eventLayout = new QVBoxLayout(eventPage);

    eventLayout->setContentsMargins(Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING, Config::CONTENT_PADDING);
    eventLayout->setSpacing(theme.spacing);

    auto* group = new maki::WidgetGroup(tr("Select event"), oclero::qlementine::TextRole::H3, eventPage);
    eventLayout->addWidget(group);

    mCapabilityLabel = new oclero::qlementine::Label(eventPage);
    mCapabilityLabel->setRole(oclero::qlementine::TextRole::H4);
    mCapabilityLabel->setWordWrap(true);
    group->addWidget(mCapabilityLabel);

    mEventCombo = new maki::SelectorWidget(tr("Event"), maki::WidgetAlignment::Vertical(), eventPage);
    mEventCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    group->addWidget(mEventCombo);

    auto* description = new oclero::qlementine::Label(tr("Description"), eventPage);
    description->setRole(oclero::qlementine::TextRole::Default);
    group->addWidget(description);

    mEventInfo = new QTextBrowser(eventPage);
    mEventInfo->setWordWrapMode(QTextOption::WrapMode::WordWrap);
    mEventInfo->setFont(theme.fontRegular);
    mEventInfo->setCursorWidth(0);
    mEventInfo->setFocusPolicy(Qt::FocusPolicy::NoFocus);
    mEventInfo->setReadOnly(true);
    mEventInfo->setContextMenuPolicy(Qt::NoContextMenu);
    mEventInfo->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    mEventInfo->setOpenLinks(false);
    mEventInfo->setOpenExternalLinks(false);
    connect(mEventInfo, &QTextBrowser::anchorClicked, this, [](const QUrl& url) { maki::TypeRegistry::instance().showDefinition(typeFromLink(url)); });

    group->addWidget(mEventInfo);

    eventLayout->addStretch();

    auto* buttons = new QHBoxLayout();
    auto* backButton = new maki::ButtonWidget(tr("Back"), eventPage);
    backButton->setIcon(":/icons/reset.svg", Config::SMALL_BUTTON_SIZE);

    mConfirmButton = new maki::ButtonWidget(tr("Confirm"), eventPage);
    mConfirmButton->setIcon(":/icons/accept.svg", Config::SMALL_BUTTON_SIZE);
    mConfirmButton->setEnabled(false);

    buttons->addWidget(backButton);
    buttons->addStretch();
    buttons->addWidget(mConfirmButton);

    eventLayout->addLayout(buttons);

    connect(backButton, &maki::ButtonWidget::valueChanged, this, &CapabilityCallSelector::showCapabilityPage);
    connect(mConfirmButton, &maki::ButtonWidget::valueChanged, this, &CapabilityCallSelector::confirmSelection);
    connect(mEventCombo, &maki::SelectorWidget::dataChanged, this, [this](const QString& text, const QVariant& data) {
      if (auto typeConfig = mSelectedCapability ? ConfigurationTable::instance().get(mSelectedCapability->getnodeId()) : nullptr)
        for (const auto& event : typeConfig->events)
          if (event.name == text)
            mEventInfo->setHtml(createInformationMessage(event));

      mConfirmButton->setEnabled(!text.isEmpty());
    });

    mStack->addWidget(eventPage);
  }
  showCapabilityPage();
}

void CapabilityCallSelector::start()
{
  showCapabilityPage();
  if (auto* search = mStack->widget(0)->findChild<maki::SearchWidget*>())
    search->widget()->setFocus();
}

void CapabilityCallSelector::buildLibraries(const QVector<std::shared_ptr<NodeSaveInfo>>& nodes)
{
  bool nodeAdded = false;
  for (const auto& node : nodes)
  {
    if (!node)
      continue;

    LOG_DEBUG("Adding {} ({}) to library selection", node->getnodeId(), node->getid());
    const auto nodeConfig = ConfigurationTable::instance().get(node->getnodeId());
    if (!nodeConfig)
      continue;

    if (nodeConfig->libraryType != Types::LibraryTypes::STRUCTURAL)
      continue;

    if (node->getnodeId() == ConfigKeys::TASK_NODE)
      continue;

    const auto events = SaveInfo::instance().getEventsOfTypeFromNode(node->getid(), {Types::CallType::TRIGGER, Types::CallType::ABORT, Types::CallType::IN});
    if (events.isEmpty())
      continue;

    const auto libId = libraryFromId(node->getnodeId());
    LibraryContainer* library = getLibrary(libId);
    library->addNode(node->getnodeId(), nodeConfig, node->getid());
    nodeAdded = true;
  }

  if (!nodeAdded)
  {
    // Just write a message that there are no capabilites available
    auto emptyLabel = new oclero::qlementine::Label(tr("There are no capabilities available or the ones available cannot be called."), mContent);
    emptyLabel->setAlignment(Qt::AlignVCenter | Qt::AlignCenter);
    emptyLabel->setRole(oclero::qlementine::TextRole::H3);
    emptyLabel->setWordWrap(true);

    // Center vertically
    if (auto* vlayout = qobject_cast<QVBoxLayout*>(mContent->layout()); vlayout)
    {
      vlayout->addStretch();
      vlayout->addWidget(emptyLabel);
    }
  }

  qobject_cast<QVBoxLayout*>(mContent->layout())->addStretch();
}

void CapabilityCallSelector::selectCapability(const QString& instanceId, const QString& capabilityType)
{
  const auto cap = ConfigurationTable::instance().get(capabilityType);
  if (!cap)
  {
    LOG_DEBUG("Could not find configuration for type: {}", capabilityType);
    return;
  }

  const auto info = SaveInfo::instance().getNodeWithId(instanceId);
  if (!info)
  {
    LOG_DEBUG("Could not find node with id: {}", instanceId);
    return;
  }

  disconnect(mEventCombo, &maki::SelectorWidget::valueChanged, this, nullptr);
  mEventCombo->widget()->clear();
  for (const auto& event : SaveInfo::instance().getEventsOfTypeFromNode(instanceId, {Types::CallType::TRIGGER, Types::CallType::ABORT, Types::CallType::IN}))
    if (!event->getid().isEmpty())
      mEventCombo->addItem(event->getname(), event->getid());

  connect(mEventCombo, &maki::SelectorWidget::valueChanged, this, [this](const QString& text) { emit eventSelected(text); });

  const auto enoughEvents = mEventCombo->widget()->count() > 0;
  // An empty event list should not allow confirmation.
  mConfirmButton->setEnabled(enoughEvents);
  updateTab(1);

  mSelectedCapability = info;
  mCapabilityLabel->setText(nameFromNodeId(capabilityType));

  if (enoughEvents)
    mEventCombo->setFocus();
}

void CapabilityCallSelector::updateTab(const int tab)
{
  if (!mStack)
    return;

  mStack->setCurrentIndex(tab);
  emit changedTabs(tab);
}

maki::ButtonWidget* CapabilityCallSelector::confirmButton() const
{
  return mConfirmButton;
}

maki::SelectorWidget* CapabilityCallSelector::eventSelector() const
{
  return mEventCombo;
}

void CapabilityCallSelector::setTouring()
{
  for (QWidget* widget = this; widget; widget = widget->parentWidget())
  {
    if (auto* canvasWidget = dynamic_cast<CanvasControlWidget*>(widget->graphicsProxyWidget()))
    {
      canvasWidget->setTouring();
      return;
    }
  }
}

void CapabilityCallSelector::confirmSelection()
{
  const auto nodeInfo = SaveInfo::instance().getNodeWithId(mNodeId);
  if (!nodeInfo)
  {
    LOG_DEBUG("No node available");
    return;
  }

  if (!mSelectedCapability)
  {
    LOG_DEBUG("No capability selected");
    return;
  }

  const QString eventName = mEventCombo->getValue();
  const QString eventId = mEventCombo->getData().toString();
  if (eventName.isEmpty() || eventId.isEmpty())
  {
    LOG_DEBUG("Selected event has empty identifier");
    return;
  }

  const auto* current = nodeInfo->getProperty(ConfigKeys::CAPABILITY);
  auto valueRecord = maki::parameterRecord(current);
  setRecordValue(valueRecord, ConfigKeys::COMPONENT, *maki::asValue(mSelectedCapability->getProperty(ConfigKeys::NAME)->getvalue()));

  const auto event = SaveInfo::instance().getEventFromNode(mSelectedCapability->getid(), eventName);
  setRecordValue(valueRecord, ConfigKeys::ARGUMENTS, maki::Value::createList(event ? event->defaultArguments() : maki::ListValue{}));

  setRecordValue(valueRecord, ConfigKeys::EVENT, maki::Value::createString(eventName));
  setRecordValue(valueRecord, ConfigKeys::COMPONENT_ID, maki::Value::createString(mSelectedCapability->getid()));
  setRecordValue(valueRecord, ConfigKeys::COMPONENT_TYPE, maki::Value::createString(mSelectedCapability->getnodeId()));
  setRecordValue(valueRecord, ConfigKeys::CALL_ID, maki::Value::createString(eventId));
  nodeInfo->setProperty(ConfigKeys::CAPABILITY, maki::Value::createRecord(valueRecord));

  emit accepted({});
  emit dismissed();
}

void CapabilityCallSelector::showCapabilityPage()
{
  if (mEventInfo)
    mEventInfo->clear();

  mSelectedCapability.reset();

  updateTab(0);
}

QString CapabilityCallSelector::libraryFromId(const QString& id) const
{
  return id.left(id.indexOf("::"));
}

LibraryContainer* CapabilityCallSelector::getLibrary(const QString& id)
{
  auto existingLib = maki::findIf(findChildren<LibraryContainer*>(),
                                  [&id](const auto& opt) { return opt->property(ConfigKeys::ID.toUtf8()).toString() == id; });
  if (existingLib)
    return *existingLib;

  auto* library = LibraryContainer::create(id, false, mContent);
  library->setProperty(ConfigKeys::ID.toUtf8(), id);
  library->setColumnCount(4);
  library->setDraggable(false);

  if (auto* scene = qobject_cast<LibraryScene*>(library->scene()))
    connect(scene, &LibraryScene::libraryNodeSelected, this,
            [this](const QString& nodeType, const QString& instanceId) { selectCapability(instanceId, nodeType); });

  return library;
}

void CapabilityCallSelector::wheelEvent(QWheelEvent* event)
{
  QWidget::wheelEvent(event);
  event->accept();
}
