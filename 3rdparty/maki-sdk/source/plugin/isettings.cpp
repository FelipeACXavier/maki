#include "plugin/isettings.h"

namespace maki
{
QString SettingField::getKey() const
{
  return mKey;
}

QString SettingField::getLabel() const
{
  return mLabel;
}

QString SettingField::getDescription() const
{
  return mDescription;
}

Value SettingField::getValue() const
{
  if (!mValue.isValid())
    return getDefaultValue();

  return mValue;
}

Value SettingField::getDefaultValue() const
{
  return mDefaultValue;
}

koda::types::TypeReference SettingField::getType() const
{
  return mType;
}

RecordValue SettingField::getMetadata() const
{
  return mMetadata;
}

void SettingField::setKey(const QString& key)
{
  mKey = key;
}

void SettingField::setLabel(const QString& label)
{
  mLabel = label;
}

void SettingField::setDescription(const QString& description)
{
  mDescription = description;
}

void SettingField::setValue(const Value& value)
{
  mValue = value;
}

void SettingField::setDefaultValue(const Value& defaultValue)
{
  mDefaultValue = defaultValue;
}

void SettingField::setType(koda::types::TypeReference type)
{
  mType = type;
}

void SettingField::setMetadata(const RecordValue& metadata)
{
  mMetadata = metadata;
}

bool SettingField::operator==(const SettingField& s) const
{
  return getKey() == s.getKey() && getLabel() == s.getLabel() && getDescription() == s.getDescription() && getValue() == s.getValue() &&
         getDefaultValue() == s.getDefaultValue() && getType() == s.getType() && getMetadata() == s.getMetadata();
}

bool SettingField::operator!=(const SettingField& s) const
{
  return !(*this == s);
}
}  // namespace maki