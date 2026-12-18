#include "config_table.h"

#include <utility>

ConfigurationTable& ConfigurationTable::instance()
{
  static ConfigurationTable table;
  return table;
}

ConfigurationTable::ConfigurationTable()
    : mMap({})
{
}

VoidResult ConfigurationTable::add(const QString& key, std::shared_ptr<NodeConfig> value)
{
  if (mMap.find(key) != mMap.end())
    return VoidResult::Failed("Key already exists");

  mMap.insert({key, value});

  return VoidResult();
}

VoidResult ConfigurationTable::replace(const QString& key, std::shared_ptr<NodeConfig> value)
{
  const auto it = mMap.find(key);
  if (it == mMap.end() || !value)
    return VoidResult::Failed("Cannot replace unknown node configuration");
  it->second = std::move(value);
  return VoidResult();
}

std::shared_ptr<NodeConfig> ConfigurationTable::get(const QString& key) const
{
  if (key.isEmpty())
    return nullptr;

  if (mMap.find(key) == mMap.end())
    return nullptr;

  return mMap.at(key);
}

const std::map<QString, std::shared_ptr<NodeConfig>> ConfigurationTable::entries() const
{
  return mMap;
}
