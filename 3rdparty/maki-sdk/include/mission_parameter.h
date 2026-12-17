#pragma once

#include <QColor>
#include <QJsonObject>
#include <QString>
#include <map>
#include <string>
#include <variant>
#include <vector>

#include "plugin/idocument.h"
#include "typing/type_reference.h"

namespace maki
{

class Value;

typedef std::vector<Value> ListValue;
typedef std::map<Value, Value> MapValue;
typedef std::map<std::string, Value> RecordValue;
typedef std::map<QString, Value> ValueMap;

struct ValueReference
{
  std::string id;
};

class Value : public IValue
{
public:
  std::variant<std::monostate, bool, int, double, std::string, RecordValue, ListValue, MapValue, QColor, QString, ValueReference> data;

  static Value createBool(bool value);
  static Value createInt(int value);
  static Value createReal(double value);
  static Value createString(const QString& value);
  static Value createList(const ListValue& value);
  static Value createRecord(const RecordValue& value);
  static Value createMap(const MapValue& value);

  bool isBool() const;
  bool isInt() const;
  bool isReal() const;
  bool isString() const;
  bool isList() const;
  bool isRecord() const;
  bool isMap() const;
  bool isReference() const;

  bool toBool() const;
  int toInt() const;
  double toDouble() const;
  QString toString() const;
  RecordValue toRecord() const;
  ListValue toList() const;
  MapValue toMap() const;
  ValueReference toReference() const;

  QString toReadable() const;

  static Value defaultValue(const koda::types::TypeReference& ref);

  // So Value can be used in sets and maps
  bool operator<(const Value& other) const;
  bool operator==(const Value& other) const;

  QJsonObject toJson() const;
  static Value fromJson(const QJsonObject& json);

  // All the stuff for the interface
  Kind kind() const override;
  bool isValid() const override;
  bool toBoolValue() const override;
  int toIntValue() const override;
  double toDoubleValue() const override;
  QString toStringValue() const override;
  IRecordValue toRecordValue() const override;
  IListValue toListValue() const override;
  IMapValue toMapValue() const override;
};

class MissionParameter : public IParameter
{
public:
  std::string id;
  std::string name;
  koda::types::TypeReference type;
  Value value;

  QString getid() const override;
  QString getname() const override;
  koda::types::TypeReference gettype() const override;
  const IValue* getvalue() const override;
  Types::ControlTypes getcontrol() const override;

  QJsonObject toJson() const;
  static Result<MissionParameter> fromJson(const QJsonObject& json);
};

QDataStream& operator<<(QDataStream& out, const maki::Value& value);
QDataStream& operator>>(QDataStream& in, maki::Value& value);

// Helpers
const maki::Value* asValue(const IValue* value);
maki::Value parameterValue(const IParameter* parameter);
maki::RecordValue parameterRecord(const IParameter* parameter);
void setRecordValue(maki::RecordValue& record, const QString& key, const Value& value);
bool recordHasField(const maki::RecordValue& record, const QString& key);
QString recordString(const maki::RecordValue& record, const QString& key);
maki::ListValue recordList(const maki::RecordValue& record, const QString& key);
const maki::Value* getProperty(const QString& key, const INode& node);
}  // namespace maki
