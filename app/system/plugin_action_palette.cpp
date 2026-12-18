#include "plugin_action_palette.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QVBoxLayout>
#include <utility>

#include "config_table.h"
#include "keys.h"
#include "logging.h"
#include "pipeline_action.h"
#include "widgets/library_container.h"
#include "widgets/library_scene.h"
#include "widgets/section.h"

PluginActionPalette::PluginActionPalette(QWidget& toolbox, std::function<int()> columns, QObject* parent)
    : QObject(parent)
    , mToolbox(&toolbox)
    , mColumns(std::move(columns))
{
}

VoidResult PluginActionPalette::registerActions(const maki::Manifest& manifest, const QList<std::shared_ptr<maki::IPipelineAction>>& actions)
{
  if (mSections.contains(manifest.id))
    return VoidResult::Failed("Pipeline palette already registered for {}", manifest.id);
  if (!mToolbox || !mToolbox->layout())
    return VoidResult::Failed("Pipeline palette is unavailable");
  if (actions.isEmpty())
    return VoidResult();

  // All JSON and NodeConfig objects are constructed in MAKI, not the plugin.
  // Keep the existing name::actionId scheme for already saved diagrams.
  QMap<QString, std::shared_ptr<NodeConfig>> definitions;
  for (const auto& action : actions)
  {
    if (!action)
      return VoidResult::Failed("Null pipeline action");

    QJsonObject node;
    node[ConfigKeys::TYPE] = action->id();
    node[ConfigKeys::BODY] = QJsonObject{{ConfigKeys::SHAPE, "ellipse"}, {ConfigKeys::TEXT_COLOR, "#FFFFFF"}, {ConfigKeys::BACKGROUND_COLOR, "#D1D1D1"},
                                         {ConfigKeys::WIDTH, 100},       {ConfigKeys::HEIGHT, 100},           {ConfigKeys::ICON, manifest.iconPath}};
    node[ConfigKeys::PORTS] = QJsonArray{"in", "out"};

    QJsonArray properties;
    properties.append(QJsonObject{{ConfigKeys::ID, "name"},
                                  {ConfigKeys::TYPE, "string"},
                                  {ConfigKeys::DEFAULT, QJsonObject{{ConfigKeys::KIND, "string"}, {ConfigKeys::VALUE, action->displayName()}}}});

    for (const auto& parameter : action->parameters())
    {
      QJsonObject property;
      property[ConfigKeys::ID] = parameter.getid();
      property[ConfigKeys::TYPE] = QString::fromStdString(parameter.gettype().toString());
      if (const auto* value = maki::asValue(parameter.getvalue()))
        property[ConfigKeys::DEFAULT] = value->toJson();
      properties.append(property);
    }
    node[ConfigKeys::PROPERTIES] = properties;

    // Round trip the data to avoid QStringLiteral/raw Qt storage from a
    // plugin binary leaking into the persistent editor definitions.
    node = QJsonDocument::fromJson(QJsonDocument(node).toJson(QJsonDocument::Compact)).object();
    auto config = std::make_shared<NodeConfig>(node);
    if (!config->isValid())
      return VoidResult::Failed("Invalid pipeline node config: {}", config->errorMessage);
    config->libraryType = Types::LibraryTypes::PIPELINE;

    const QString key = QString("%1::%2").arg(manifest.name, config->type);
    config->type = key;
    if (definitions.contains(key) || (ConfigurationTable::instance().get(key) && mDefinitionOwners.value(key) != manifest.id))
      return VoidResult::Failed("Duplicate pipeline node type '{}'", key);
    definitions.insert(key, std::move(config));
  }

  auto* view = LibraryContainer::create(manifest.name, true, mToolbox.data());
  auto* section = view->parentWidget();
  while (section && !qobject_cast<SectionWidget*>(section))
    section = section->parentWidget();
  auto* container = qobject_cast<SectionWidget*>(section);
  if (!container)
  {
    delete view;
    return VoidResult::Failed("Could not locate plugin palette section");
  }

  // Insert before the usual trailing stretch when loading at runtime.
  if (auto* layout = qobject_cast<QVBoxLayout*>(mToolbox->layout()); layout && layout->count() >= 2 && layout->itemAt(layout->count() - 2)->spacerItem())
  {
    layout->removeWidget(container);
    layout->insertWidget(layout->count() - 1, container);
  }

  mSections.insert(manifest.id, container);
  view->setColumnCount(mColumns ? mColumns() : 2);
  if (auto* scene = qobject_cast<LibraryScene*>(view->scene()))
    connect(scene, &LibraryScene::libraryNodeSelected, this, &PluginActionPalette::libraryNodeSelected);

  for (auto it = definitions.cbegin(); it != definitions.cend(); ++it)
  {
    auto add = view->addNode(it.key(), it.value());
    if (!add)
    {
      removePlugin(manifest.id);
      return add;
    }

    auto& table = ConfigurationTable::instance();
    const auto result = table.get(it.key()) ? table.replace(it.key(), it.value()) : table.add(it.key(), it.value());
    if (!result)
    {
      removePlugin(manifest.id);
      return result;
    }
    mDefinitionOwners.insert(it.key(), manifest.id);
  }

  return VoidResult();
}

void PluginActionPalette::removePlugin(const QString& pluginId)
{
  auto section = mSections.take(pluginId);
  if (section)
    delete section.data();

  // Configurations remain as host-only placeholders for existing diagrams.
  // No IPipelineAction, factory or plugin callback is retained here.
}
