#pragma once
#include <QString>
#include <QVariant>

#include "mission_parameter.h"
#include "result.h"
#include "types.h"
#include "typing/type_reference.h"

namespace maki
{

struct PluginVersion;

class SettingField
{
public:
  SettingField() = default;

  QString getKey() const
  {
    return mKey;
  }

  QString getLabel() const
  {
    return mLabel;
  }

  QString getDescription() const
  {
    return mDescription;
  }

  Value getValue() const
  {
    if (!mValue.isValid())
      return getDefaultValue();

    return mValue;
  }

  Value getDefaultValue() const
  {
    return mDefaultValue;
  }

  koda::types::TypeReference getType() const
  {
    return mType;
  }

  RecordValue getMetadata() const
  {
    return mMetadata;
  }

  void setKey(const QString& key)
  {
    mKey = key;
  }

  void setLabel(const QString& label)
  {
    mLabel = label;
  }

  void setDescription(const QString& description)
  {
    mDescription = description;
  }

  void setValue(const Value& value)
  {
    mValue = value;
  }

  void setDefaultValue(const Value& defaultValue)
  {
    mDefaultValue = defaultValue;
  }

  void setType(koda::types::TypeReference type)
  {
    mType = type;
  }

  void setMetadata(const RecordValue& metadata)
  {
    mMetadata = metadata;
  }

  bool operator==(const SettingField& s) const
  {
    return getKey() == s.getKey() && getLabel() == s.getLabel() && getDescription() == s.getDescription() && getValue() == s.getValue() &&
           getDefaultValue() == s.getDefaultValue() && getType() == s.getType() && getMetadata() == s.getMetadata();
  }

  bool operator!=(const SettingField& s) const
  {
    return !(*this == s);
  }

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
