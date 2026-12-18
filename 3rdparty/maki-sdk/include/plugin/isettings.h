#pragma once
#include <QString>
#include <QVariant>

#include "mission_parameter.h"
#include "result.h"
#include "typing/type_reference.h"

namespace maki
{
struct PluginVersion;

class SettingField
{
public:
  SettingField() = default;

  QString getKey() const;
  QString getLabel() const;
  QString getDescription() const;
  Value getValue() const;
  Value getDefaultValue() const;

  koda::types::TypeReference getType() const;
  RecordValue getMetadata() const;

  void setKey(const QString& key);
  void setLabel(const QString& label);

  void setDescription(const QString& description);
  void setValue(const Value& value);
  void setDefaultValue(const Value& defaultValue);
  void setType(koda::types::TypeReference type);
  void setMetadata(const RecordValue& metadata);

  bool operator==(const SettingField& s) const;
  bool operator!=(const SettingField& s) const;

private:
  QString mKey;
  QString mLabel;
  QString mDescription;
  Value mValue;
  Value mDefaultValue;
  koda::types::TypeReference mType;
  RecordValue mMetadata;
};

class ISettings
{
public:
  virtual ~ISettings() = default;

  virtual VoidResult registerSettings(const QString& id, const maki::PluginVersion version, const QString& iconPath, const QVector<SettingField>& settings) = 0;
  virtual QVector<maki::SettingField> getPluginSettings(const QString& id) const = 0;
};

}  // namespace maki
