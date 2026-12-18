#include "plugin_tab.h"

#include <QGraphicsScene>
#include <QMenu>
#include <QScopedValueRollback>
#include <QSet>
#include <algorithm>
#include <exception>
#include <utility>

#include "app_paths.h"
#include "logging.h"
#include "notifications.h"
#include "plugin_view.h"
#include "widgets/editor/editor_workspace.h"

namespace
{
QString owned(const QString& text)
{
  return QString(text.constData(), text.size());
}

QString editorId(const QString& kind, const QString& owner, const QString& localId)
{
  return "plugin." + kind + "/" + owner + "/" + localId;
}

// Render plugin-provided QIcon engines/resources into host-owned pixmaps.
QIcon snapshotIcon(const QIcon& source)
{
  if (source.isNull())
    return QIcon(":/icons/tool-tab.svg");
  QIcon icon;
  for (int size : {16, 24, 32, 64})
    icon.addPixmap(source.pixmap(size, size));
  return icon;
}
}  // namespace

PluginTab::PluginTab(QMenu* menu, QMenu* toolsMenu, maki::EditorWorkspace* workspace, QObject* parent)
    : QObject(parent)
    , mMenu(menu)
    , mToolsMenu(toolsMenu)
    , mWorkspace(workspace)
{
}

PluginTab::~PluginTab()
{
  // PluginManager must shut down before the UI registry is destroyed.
  Q_ASSERT(mOwners.isEmpty());
}

bool PluginTab::isDispatching() const
{
  return mDispatchDepth != 0;
}

VoidResult PluginTab::registerContributions(const QString& pluginId, const QString& name, const QVector<maki::plugin::ViewContribution>& views,
                                            const QVector<maki::plugin::Tool>& tools)
{
  if (isDispatching() || mOwners.contains(pluginId))
    return VoidResult::Failed("UI contributions already active or busy: {}", pluginId);
  if (!mMenu || !mToolsMenu || !mWorkspace)
    return VoidResult::Failed("Plugin UI is unavailable");

  QScopedValueRollback<int> dispatch(mDispatchDepth, mDispatchDepth + 1);
  Owner entry;
  for (const auto& view : views)
  {
    if (!AppPaths::validStorageKey(view.id) || !view.update || entry.views.contains(view.id))
      return VoidResult::Failed("Invalid or duplicate view '{}'", view.id);

    auto copy = view;
    copy.id = owned(view.id);
    copy.name = owned(view.name);
    const auto key = copy.id;
    entry.views.insert(key, std::move(copy));
  }

  for (const auto& tool : tools)
  {
    const bool validCallback = std::visit(
      [](const auto& impl) {
        if constexpr (requires { impl.create; })
          return bool(impl.create);
        else
          return bool(impl.launch);
      },
      tool.implementation);
    if (!AppPaths::validStorageKey(tool.id) || !validCallback || entry.tools.contains(tool.id))
      return VoidResult::Failed("Invalid or duplicate tool '{}'", tool.id);

    auto copy = tool;
    copy.id = owned(tool.id);
    copy.name = owned(tool.name);
    copy.description = owned(tool.description);
    copy.icon = snapshotIcon(tool.icon);
    const auto key = copy.id;
    entry.tools.insert(key, std::move(copy));
  }

  const auto owner = owned(pluginId);
  mOwners.insert(owner, std::move(entry));
  auto& registered = mOwners[owner];

  if (!registered.views.isEmpty())
  {
    registered.viewsMenu = mMenu->addMenu(owned(name));
    for (const auto& view : std::as_const(registered.views))
    {
      auto* action = registered.viewsMenu->addAction(view.name);
      const auto key = owner + "/" + view.id;
      connect(action, &QAction::triggered, this, [this, key] { openScene(key); });
    }
  }

  if (!registered.tools.isEmpty())
  {
    registered.toolsMenu = mToolsMenu->addMenu(owned(name));
    for (const auto& tool : std::as_const(registered.tools))
    {
      auto* action = registered.toolsMenu->addAction(tool.icon, tool.name);
      action->setToolTip(tool.description);
      connect(action, &QAction::triggered, this, [this, owner, id = tool.id] {
        auto result = openTool(owner, id);
        if (!result)
          NOTIFY_WARNING("Plugin tool", "{}", result.ErrorMessage());
      });
    }
  }

  return VoidResult();
}

void PluginTab::rememberWidget(Owner& owner, QWidget* widget)
{
  owner.widgets.erase(std::remove_if(owner.widgets.begin(), owner.widgets.end(), [](const auto& w) { return w.isNull(); }), owner.widgets.end());
  owner.widgets.append(QPointer<QWidget>(widget));
}

void PluginTab::openScene(const QString& key)
{
  const auto ownerId = key.section('/', 0, 0);
  const auto localId = key.section('/', 1, 1);
  if (!mWorkspace || !mOwners.contains(ownerId))
    return;
  auto& owner = mOwners[ownerId];
  if (owner.retiring || !owner.views.contains(localId))
    return;

  QScopedValueRollback<int> dispatch(mDispatchDepth, mDispatchDepth + 1);
  const auto id = editorId("view", ownerId, localId);
  if (mWorkspace->activateEditor(id))
    return;

  auto* view = new PluginView();
  view->setScene(new QGraphicsScene(view));
  rememberWidget(owner, view);

  const auto& contribution = owner.views[localId];
  if (mWorkspace->addEditor(id, view, contribution.name, QIcon(":/icons/plugin.svg"), true, true) != view)
  {
    delete view;
    return;
  }
  updateScene(key);
}

void PluginTab::updateScene(const QString& key)
{
  const auto ownerId = key.section('/', 0, 0);
  const auto localId = key.section('/', 1, 1);
  if (!mWorkspace || !mOwners.contains(ownerId))
    return;
  auto& owner = mOwners[ownerId];
  if (owner.retiring || !owner.views.contains(localId))
    return;

  auto* view = qobject_cast<PluginView*>(mWorkspace->findEditor(editorId("view", ownerId, localId)));
  if (!view)
    return;  // A closed view is rebuilt when next opened.

  QScopedValueRollback<int> dispatch(mDispatchDepth, mDispatchDepth + 1);
  QPointer<PluginView> guard(view);
  try
  {
    auto result = owner.views[localId].update(view->scene());
    if (!result)
      LOG_WARNING("{}", result.ErrorMessage());
    if (guard)
      guard->fitInView(guard->scene()->sceneRect(), Qt::KeepAspectRatio);
  } catch (const std::exception& e)
  {
    LOG_WARNING("Plugin view '{}' failed: {}", key, e.what());
  } catch (...)
  {
    LOG_WARNING("Plugin view '{}' failed", key);
  }
}

VoidResult PluginTab::openTool(const QString& ownerId, const QString& localId)
{
  auto it = mOwners.find(ownerId);
  if (it == mOwners.end() || it->retiring || !it->tools.contains(localId) || !mWorkspace)
    return VoidResult::Failed("Tool unavailable: {}/{}", ownerId, localId);

  QScopedValueRollback<int> dispatch(mDispatchDepth, mDispatchDepth + 1);
  const auto& tool = it->tools[localId];
  try
  {
    if (const auto* internal = std::get_if<maki::plugin::Tool::InternalTool>(&tool.implementation))
    {
      const auto id = editorId("tool", ownerId, localId);
      if (mWorkspace->activateEditor(id))
        return VoidResult();

      // The factory transfers ownership of a fresh widget to the host.
      auto* widget = internal->create(mWorkspace.data());
      if (!widget)
        return VoidResult::Failed("Tool '{}' did not create a widget", localId);
      rememberWidget(it.value(), widget);
      if (mWorkspace->addEditor(id, widget, tool.name, tool.icon, true, true) != widget)
      {
        delete widget;
        return VoidResult::Failed("Could not open tool '{}'", localId);
      }
      return VoidResult();
    }

    return std::get<maki::plugin::Tool::ExternalTool>(tool.implementation).launch();
  } catch (const std::exception& e)
  {
    return VoidResult::Failed("Tool '{}' failed: {}", localId, e.what());
  } catch (...)
  {
    return VoidResult::Failed("Tool '{}' failed", localId);
  }
}

VoidResult PluginTab::deregisterPlugin(const QString& pluginId)
{
  if (isDispatching())
    return VoidResult::Failed("A plugin UI callback is executing");

  auto it = mOwners.find(pluginId);
  if (it == mOwners.end())
    return VoidResult();

  QScopedValueRollback<int> dispatch(mDispatchDepth, mDispatchDepth + 1);
  it->retiring = true;

  // Destroy menus first: their actions can no longer invoke plugin code.
  if (it->viewsMenu)
    delete it->viewsMenu.data();
  if (it->toolsMenu)
    delete it->toolsMenu.data();

  for (const auto& widget : std::as_const(it->widgets))
  {
    if (!widget)
      continue;
    if (mWorkspace)
    {
      const auto id = mWorkspace->editorId(widget.data());
      if (!id.isEmpty() && !mWorkspace->closeEditor(id))
        return VoidResult::Failed("Could not close plugin editor '{}'", id);
    }
    // closeEditor uses deleteLater. Actual destruction must happen now.
    if (widget)
      delete widget.data();
  }

  // Factories and scene callbacks are also destroyed before unloading.
  mOwners.erase(it);
  return VoidResult();
}

void PluginTab::onThemeChanged()
{
  QScopedValueRollback<int> dispatch(mDispatchDepth, mDispatchDepth + 1);
  for (auto owner = mOwners.cbegin(); owner != mOwners.cend(); ++owner)
    if (!owner->retiring)
      for (const auto& view : owner->views)
        updateScene(owner.key() + "/" + view.id);
}

maki::Theme PluginTab::currentTheme()
{
  auto* qlementineStyle = oclero::qlementine::appStyle();
  if (qlementineStyle)
    return qlementineToMaki(qlementineStyle->theme());

  return maki::Theme{};
}

maki::Theme PluginTab::qlementineToMaki(const oclero::qlementine::Theme& theme) const
{
  maki::Theme vars;

  // This is a bit stupid, but at least it is explicit and the compiler should be able to optimize it
  vars.backgroundColorMain1 = theme.backgroundColorMain1;
  vars.backgroundColorMain2 = theme.backgroundColorMain2;
  vars.backgroundColorMain3 = theme.backgroundColorMain3;
  vars.backgroundColorMain4 = theme.backgroundColorMain4;
  vars.backgroundColorMainTransparent = theme.backgroundColorMainTransparent;
  vars.backgroundColorWorkspace = theme.backgroundColorWorkspace;
  vars.backgroundColorTabBar = theme.backgroundColorTabBar;
  vars.neutralColor = theme.neutralColor;
  vars.neutralColorHovered = theme.neutralColorHovered;
  vars.neutralColorPressed = theme.neutralColorPressed;
  vars.neutralColorDisabled = theme.neutralColorDisabled;
  vars.neutralColorTransparent = theme.neutralColorTransparent;
  vars.focusColor = theme.focusColor;
  vars.primaryColor = theme.primaryColor;
  vars.primaryColorHovered = theme.primaryColorHovered;
  vars.primaryColorPressed = theme.primaryColorPressed;
  vars.primaryColorDisabled = theme.primaryColorDisabled;
  vars.primaryColorTransparent = theme.primaryColorTransparent;
  vars.primaryColorForeground = theme.primaryColorForeground;
  vars.primaryColorForegroundHovered = theme.primaryColorForegroundHovered;
  vars.primaryColorForegroundPressed = theme.primaryColorForegroundPressed;
  vars.primaryColorForegroundDisabled = theme.primaryColorForegroundDisabled;
  vars.primaryColorForegroundTransparent = theme.primaryColorForegroundTransparent;
  vars.primaryAlternativeColor = theme.primaryAlternativeColor;
  vars.primaryAlternativeColorHovered = theme.primaryAlternativeColorHovered;
  vars.primaryAlternativeColorPressed = theme.primaryAlternativeColorPressed;
  vars.primaryAlternativeColorDisabled = theme.primaryAlternativeColorDisabled;
  vars.primaryAlternativeColorTransparent = theme.primaryAlternativeColorTransparent;
  vars.secondaryColor = theme.secondaryColor;
  vars.secondaryColorHovered = theme.secondaryColorHovered;
  vars.secondaryColorPressed = theme.secondaryColorPressed;
  vars.secondaryColorDisabled = theme.secondaryColorDisabled;
  vars.secondaryColorTransparent = theme.secondaryColorTransparent;
  vars.secondaryColorForeground = theme.secondaryColorForeground;
  vars.secondaryColorForegroundHovered = theme.secondaryColorForegroundHovered;
  vars.secondaryColorForegroundPressed = theme.secondaryColorForegroundPressed;
  vars.secondaryColorForegroundDisabled = theme.secondaryColorForegroundDisabled;
  vars.secondaryColorForegroundTransparent = theme.secondaryColorForegroundTransparent;
  vars.secondaryAlternativeColor = theme.secondaryAlternativeColor;
  vars.secondaryAlternativeColorHovered = theme.secondaryAlternativeColorHovered;
  vars.secondaryAlternativeColorPressed = theme.secondaryAlternativeColorPressed;
  vars.secondaryAlternativeColorDisabled = theme.secondaryAlternativeColorDisabled;
  vars.secondaryAlternativeColorTransparent = theme.secondaryAlternativeColorTransparent;
  vars.statusColorSuccess = theme.statusColorSuccess;
  vars.statusColorSuccessHovered = theme.statusColorSuccessHovered;
  vars.statusColorSuccessPressed = theme.statusColorSuccessPressed;
  vars.statusColorSuccessDisabled = theme.statusColorSuccessDisabled;
  vars.statusColorInfo = theme.statusColorInfo;
  vars.statusColorInfoHovered = theme.statusColorInfoHovered;
  vars.statusColorInfoPressed = theme.statusColorInfoPressed;
  vars.statusColorInfoDisabled = theme.statusColorInfoDisabled;
  vars.statusColorWarning = theme.statusColorWarning;
  vars.statusColorWarningHovered = theme.statusColorWarningHovered;
  vars.statusColorWarningPressed = theme.statusColorWarningPressed;
  vars.statusColorWarningDisabled = theme.statusColorWarningDisabled;
  vars.statusColorError = theme.statusColorError;
  vars.statusColorErrorHovered = theme.statusColorErrorHovered;
  vars.statusColorErrorPressed = theme.statusColorErrorPressed;
  vars.statusColorErrorDisabled = theme.statusColorErrorDisabled;
  vars.statusColorForeground = theme.statusColorForeground;
  vars.statusColorForegroundHovered = theme.statusColorForegroundHovered;
  vars.statusColorForegroundPressed = theme.statusColorForegroundPressed;
  vars.statusColorForegroundDisabled = theme.statusColorForegroundDisabled;
  vars.shadowColor1 = theme.shadowColor1;
  vars.shadowColor2 = theme.shadowColor2;
  vars.shadowColor3 = theme.shadowColor3;
  vars.shadowColorTransparent = theme.shadowColorTransparent;
  vars.borderColor = theme.borderColor;
  vars.borderColorHovered = theme.borderColorHovered;
  vars.borderColorPressed = theme.borderColorPressed;
  vars.borderColorDisabled = theme.borderColorDisabled;
  vars.borderColorTransparent = theme.borderColorTransparent;
  vars.semiTransparentColor1 = theme.semiTransparentColor1;
  vars.semiTransparentColor2 = theme.semiTransparentColor2;
  vars.semiTransparentColor3 = theme.semiTransparentColor3;
  vars.semiTransparentColor4 = theme.semiTransparentColor4;
  vars.semiTransparentColorTransparent = theme.semiTransparentColorTransparent;
  vars.useSystemFonts = theme.useSystemFonts;
  vars.fontSize = theme.fontSize;
  vars.fontSizeMonospace = theme.fontSizeMonospace;
  vars.fontSizeH1 = theme.fontSizeH1;
  vars.fontSizeH2 = theme.fontSizeH2;
  vars.fontSizeH3 = theme.fontSizeH3;
  vars.fontSizeH4 = theme.fontSizeH4;
  vars.fontSizeH5 = theme.fontSizeH5;
  vars.fontSizeS1 = theme.fontSizeS1;
  vars.animationDuration = theme.animationDuration;
  vars.focusAnimationDuration = theme.focusAnimationDuration;
  vars.sliderAnimationDuration = theme.sliderAnimationDuration;
  vars.borderRadius = theme.borderRadius;
  vars.checkBoxBorderRadius = theme.checkBoxBorderRadius;
  vars.menuItemBorderRadius = theme.menuItemBorderRadius;
  vars.menuBarItemBorderRadius = theme.menuBarItemBorderRadius;
  vars.borderWidth = theme.borderWidth;
  vars.controlHeightLarge = theme.controlHeightLarge;
  vars.controlHeightMedium = theme.controlHeightMedium;
  vars.controlHeightSmall = theme.controlHeightSmall;
  vars.controlDefaultWidth = theme.controlDefaultWidth;
  vars.dialMarkLength = theme.dialMarkLength;
  vars.dialMarkThickness = theme.dialMarkThickness;
  vars.dialTickLength = theme.dialTickLength;
  vars.dialTickSpacing = theme.dialTickSpacing;
  vars.dialGrooveThickness = theme.dialGrooveThickness;
  vars.focusBorderWidth = theme.focusBorderWidth;
  vars.iconSize = theme.iconSize;
  vars.iconSizeMedium = theme.iconSizeMedium;
  vars.iconSizeLarge = theme.iconSizeLarge;
  vars.iconSizeExtraSmall = theme.iconSizeExtraSmall;
  vars.sliderTickSize = theme.sliderTickSize;
  vars.sliderTickSpacing = theme.sliderTickSpacing;
  vars.sliderTickThickness = theme.sliderTickThickness;
  vars.sliderGrooveHeight = theme.sliderGrooveHeight;
  vars.progressBarGrooveHeight = theme.progressBarGrooveHeight;
  vars.spacing = theme.spacing;
  vars.scrollBarThicknessFull = theme.scrollBarThicknessFull;
  vars.scrollBarThicknessSmall = theme.scrollBarThicknessSmall;
  vars.scrollBarMargin = theme.scrollBarMargin;
  vars.tabBarPaddingTop = theme.tabBarPaddingTop;
  vars.tabBarTabMaxWidth = theme.tabBarTabMaxWidth;
  vars.tabBarTabMinWidth = theme.tabBarTabMinWidth;
  // Fonts
  vars.fontRegular = theme.fontRegular;
  vars.fontBold = theme.fontBold;
  vars.fontH1 = theme.fontH1;
  vars.fontH2 = theme.fontH2;
  vars.fontH3 = theme.fontH3;
  vars.fontH4 = theme.fontH4;
  vars.fontH5 = theme.fontH5;
  vars.fontCaption = theme.fontCaption;
  vars.fontMonospace = theme.fontMonospace;
  vars.palette = theme.palette;

  return vars;
}
