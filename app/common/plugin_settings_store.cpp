#include "plugin_settings_store.h"

#include <QJsonDocument>
#include <QMetaType>
#include <QSet>
#include <QSettings>
#include <algorithm>
#include <cmath>

#include "app_configs.h"
#include "app_paths.h"
#include "logging.h"
#include "macros.h"
#include "plugin/iplugin.h"

namespace
{
using maki::SettingField;
using maki::Value;

QByteArray encode(const Value& value)
{
  // Use MAKI's existing tagged Value serialization. No schema is persisted.
  return QJsonDocument(value.toJson()).toJson(QJsonDocument::Compact);
}

Value decode(const QVariant& raw)
{
  QJsonObject object;
  if (raw.metaType().id() == QMetaType::QJsonObject)
    object = raw.toJsonObject();  // Legacy QSettings format.
  else
  {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(raw.toByteArray(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
      return {};
    object = doc.object();
  }

  const auto value = Value::fromJson(object);
  // fromJson() uses permissive conversions; reject corrupt/non-canonical input.
  if (!value.isValid() || value.toJson() != object)
    return {};
  return value;
}

bool compatible(const SettingField& field, const Value& value)
{
  if (!value.isValid() || value.isReference())
    return false;
  const auto def = field.getDefaultValue();
  if (!def.isValid())
    return false;
  if (def.isString() ? !value.isString() : def.kind() != value.kind())
    return false;

  // Check the declared primitive type as well as the default's storage kind.
  // Named/composite fields retain their existing Value kind; deeper validation
  // for arbitrary KODA schemas belongs to the future schema validator.
  if (field.getType().isPrimitive())
  {
    using P = koda::types::PrimitiveKind;
    switch (field.getType().primitiveKind())
    {
      case P::Bool:
        if (!value.isBool())
          return false;
        break;
      case P::Int8:
        if (!value.isInt() || value.toInt() < -128 || value.toInt() > 127)
          return false;
        break;
      case P::UInt8:
        if (!value.isInt() || value.toInt() < 0 || value.toInt() > 255)
          return false;
        break;
      case P::Int16:
        if (!value.isInt() || value.toInt() < -32768 || value.toInt() > 32767)
          return false;
        break;
      case P::UInt16:
        if (!value.isInt() || value.toInt() < 0 || value.toInt() > 65535)
          return false;
        break;
      case P::Int32:
      case P::Int64:
        if (!value.isInt())
          return false;
        break;
      case P::UInt32:
      case P::UInt64:
        if (!value.isInt() || value.toInt() < 0)
          return false;
        break;
      case P::Float32:
      case P::Float64:
        if (!value.isReal())
          return false;
        break;
      case P::String:
        if (!value.isString())
          return false;
        break;
      case P::Unknown:
      case P::Void:
        return false;
      default:
        break;
    }
  }
  // Respect existing numeric min/max metadata.
  if (value.isInt() || value.isReal())
  {
    const double number = value.isInt() ? value.toInt() : value.toDouble();
    if (!std::isfinite(number))
      return false;
    const auto metadata = field.getMetadata();
    const auto bound = [](const Value& v) { return v.isInt() ? v.toInt() : v.toDouble(); };
    if (auto min = metadata.find("min"); min != metadata.end() && number < bound(min->second))
      return false;
    if (auto max = metadata.find("max"); max != metadata.end() && number > bound(max->second))
      return false;
  }
  return true;
}

QString ownString(const QString& s)
{
  // Avoid retaining QStringLiteral storage in a plugin binary.
  return QString(s.constData(), s.size());
}

SettingField copyDefinition(const SettingField& incoming)
{
  SettingField field;
  field.setKey(ownString(incoming.getKey()));
  field.setLabel(ownString(incoming.getLabel()));
  field.setDescription(ownString(incoming.getDescription()));
  field.setType(incoming.getType());
  field.setDefaultValue(decode(encode(incoming.getDefaultValue())));
  field.setMetadata(decode(encode(Value::createRecord(incoming.getMetadata()))).toRecord());
  // Intentionally do not copy any incoming current value: the store owns it.
  return field;
}

const SettingField* findField(const QVector<SettingField>& fields, const QString& key)
{
  const auto it = std::find_if(fields.cbegin(), fields.cend(), [&key](const auto& field) { return field.getKey() == key; });
  return it == fields.cend() ? nullptr : &*it;
}
}  // namespace

PluginSettingsStore::PluginSettingsStore(const QDir& configDir)
    : mPluginDir(configDir.filePath("plugins"))
{
}

QString PluginSettingsStore::filePath(const QString& pluginId) const
{
  return mPluginDir.filePath(pluginId + ".ini");
}

VoidResult PluginSettingsStore::discover(const maki::Manifest& manifest)
{
  if (!AppPaths::validStorageKey(manifest.id))
    return VoidResult::Failed("Invalid plugin ID: {}", manifest.id);

  for (const auto& entry : mEntries)
    if (entry.id.compare(manifest.id, Qt::CaseInsensitive) == 0)
      return VoidResult::Failed("Duplicate plugin ID: {}", manifest.id);

  RETURN_ON_FAILURE(importLegacy(manifest.id, manifest.name));

  PluginSettingsEntry entry;
  entry.id = ownString(manifest.id);
  entry.name = ownString(manifest.name);
  entry.version = ownString(manifest.version);
  entry.iconPath = ownString(manifest.iconPath);
  mEntries.insert(entry.id, entry);
  return VoidResult();
}

VoidResult PluginSettingsStore::updateManifest(const maki::Manifest& manifest)
{
  auto entry = mEntries.find(manifest.id);
  if (entry == mEntries.end())
    return VoidResult::Failed("Plugin not discovered: {}", manifest.id);

  entry->name = ownString(manifest.name);
  entry->version = ownString(manifest.version);
  entry->iconPath = ownString(manifest.iconPath);
  return VoidResult();
}

Result<QVector<SettingField>> PluginSettingsStore::registerDefinitions(const QString& pluginId, const QVector<SettingField>& definitions)
{
  auto entry = mEntries.find(pluginId);
  if (entry == mEntries.end())
    return Result<QVector<SettingField>>::Failed("Plugin not discovered: {}", pluginId);

  QSettings settings(filePath(pluginId), QSettings::IniFormat);
  settings.beginGroup("Values");
  QVector<SettingField> effective;
  effective.reserve(definitions.size());
  QSet<QString> keys;
  for (const auto& incoming : definitions)
  {
    auto field = copyDefinition(incoming);
    const auto key = field.getKey();
    if (!AppPaths::validStorageKey(key) || keys.contains(key.toCaseFolded()) || !field.getType().isValid() || !compatible(field, field.getDefaultValue()))
      return Result<QVector<SettingField>>::Failed("Invalid or duplicate setting definition '{}' for {}", key, pluginId);

    keys.insert(key.toCaseFolded());
    if (settings.contains(key))
    {
      auto saved = decode(settings.value(key));
      if (compatible(field, saved))
        field.setValue(saved);
      else
        LOG_WARNING("Ignoring incompatible setting {} for {}", key, pluginId);
    }
    effective.append(field);
  }
  settings.endGroup();
  if (settings.status() != QSettings::NoError)
    return Result<QVector<SettingField>>::Failed("Could not read settings for {}", pluginId);

  entry->settings = effective;
  entry->hasDefinitions = true;
  return effective;
}

QVector<PluginSettingsEntry> PluginSettingsStore::entries() const
{
  return mEntries.values();
}

QVector<SettingField> PluginSettingsStore::getPluginSettings(const QString& id) const
{
  auto entry = mEntries.constFind(id);
  if (entry != mEntries.cend())
    return entry->settings;

  // Transitional SDK compatibility for callers using languageName().
  for (const auto& candidate : mEntries)
    if (candidate.name == id)
      return candidate.settings;
  return {};
}

VoidResult PluginSettingsStore::validateValues(const QString& pluginId, const maki::ValueMap& values) const
{
  auto entry = mEntries.constFind(pluginId);
  if (entry == mEntries.cend() || !entry->hasDefinitions)
    return VoidResult::Failed("Settings schema unavailable for {}", pluginId);

  for (const auto& [key, value] : values)
  {
    const auto* field = findField(entry->settings, key);
    if (!field || !compatible(*field, value))
      return VoidResult::Failed("Invalid value for {} / {}", pluginId, key);
  }
  return VoidResult();
}

VoidResult PluginSettingsStore::saveValues(const QString& pluginId, const maki::ValueMap& values)
{
  RETURN_ON_FAILURE(validateValues(pluginId, values));
  if (values.empty())
    return VoidResult();

  QSettings settings(filePath(pluginId), QSettings::IniFormat);
  settings.beginGroup("Values");
  auto& fields = mEntries[pluginId].settings;
  for (const auto& [key, value] : values)
  {
    const auto* definition = findField(fields, key);
    // Resetting to default removes the override so later defaults can evolve.
    if (value == definition->getDefaultValue())
      settings.remove(key);
    else
      settings.setValue(key, encode(value));
  }
  settings.endGroup();
  settings.sync();
  if (settings.status() != QSettings::NoError)
    return VoidResult::Failed("Could not save settings for {}", pluginId);

  for (auto& field : fields)
    if (auto it = values.find(field.getKey()); it != values.end())
      field.setValue(decode(encode(it->second)));
  return VoidResult();
}

VoidResult PluginSettingsStore::importLegacy(const QString& pluginId, const QString& legacyName) const
{
  if (!QDir().mkpath(mPluginDir.absolutePath()))
    return VoidResult::Failed("Could not create the plugin settings directory");
  QSettings settings(filePath(pluginId), QSettings::IniFormat);
  if (settings.value("Migration/legacyImported", false).toBool())
    return VoidResult();

  QSettings old(Config::ORGANIZATION_NAME, Config::APPLICATION_NAME);
  old.beginGroup("Plugins/" + legacyName);
  for (const auto& key : old.childGroups())
  {
    if (!AppPaths::validStorageKey(key) || settings.contains("Values/" + key))
      continue;
    const auto value = decode(old.value(key + "/value"));
    if (value.isValid())
      settings.setValue("Values/" + key, encode(value));
  }
  old.endGroup();
  if (old.status() != QSettings::NoError)
    return VoidResult::Failed("Could not read legacy settings for {}", pluginId);

  settings.setValue("Migration/legacyImported", true);
  settings.sync();
  if (settings.status() != QSettings::NoError)
    return VoidResult::Failed("Could not migrate settings for {}", pluginId);
  return VoidResult();
}
