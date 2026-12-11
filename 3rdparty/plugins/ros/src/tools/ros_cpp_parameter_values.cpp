#include "ros_cpp_parameter_values.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStringList>

#include <charconv>
#include <cmath>
#include <stdexcept>

namespace maki::ros_parameters
{
namespace
{
using Value = rcl_interfaces::msg::ParameterValue;

QString stringText(const QString& value)
{
  const auto json = QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact);
  return QString::fromUtf8(json.mid(1, json.size() - 2));
}

QString doubleText(double value)
{
  if (std::isnan(value)) return QStringLiteral("NaN");
  if (std::isinf(value)) return value < 0 ? QStringLiteral("-Infinity") : QStringLiteral("Infinity");
  char buffer[64];
  const auto conversion = std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (conversion.ec == std::errc{})
    return QString::fromLatin1(buffer, conversion.ptr - buffer);
  return QString::number(value, 'g', 17);
}

QString boolText(bool value)
{
  return value ? QStringLiteral("true") : QStringLiteral("false");
}

template<typename Range, typename Convert>
QString arrayText(const Range& range, Convert convert)
{
  QStringList parts;
  for (const auto& item : range)
    parts.append(convert(item));
  return QStringLiteral("[") + parts.join(QStringLiteral(", ")) + QStringLiteral("]");
}

QJsonValue parseJson(const QString& text)
{
  QJsonParseError error;
  const auto doc = QJsonDocument::fromJson((QStringLiteral("[") + text + QStringLiteral("]")).toUtf8(), &error);
  if (error.error != QJsonParseError::NoError || !doc.isArray() || doc.array().size() != 1)
    throw std::invalid_argument("Expected one valid JSON value");
  return doc.array().first();
}

int64_t parseInteger(const QString& text)
{
  static const QRegularExpression pattern(QStringLiteral("^-?(0|[1-9][0-9]*)$"));
  const auto token = text.trimmed();
  bool ok = false;
  const qlonglong number = token.toLongLong(&ok);
  if (!ok || !pattern.match(token).hasMatch())
    throw std::invalid_argument("Expected a signed 64-bit JSON integer");
  return static_cast<int64_t>(number);
}

QStringList integerTokens(const QString& text)
{
  const auto trimmed = text.trimmed();
  if (!trimmed.startsWith('[') || !trimmed.endsWith(']'))
    throw std::invalid_argument("Expected an integer array");
  const auto inner = trimmed.mid(1, trimmed.size() - 2).trimmed();
  return inner.isEmpty() ? QStringList{} : inner.split(',');
}

bool parseBool(const QJsonValue& value)
{
  if (!value.isBool()) throw std::invalid_argument("Expected true or false");
  return value.toBool();
}

double parseDouble(const QJsonValue& value)
{
  if (!value.isDouble() || !std::isfinite(value.toDouble()))
    throw std::invalid_argument("Expected a finite double");
  return value.toDouble();
}

std::string parseString(const QJsonValue& value)
{
  if (!value.isString()) throw std::invalid_argument("Expected a JSON string, e.g. \"map\"");
  return value.toString().toStdString();
}

QJsonArray parseArray(const QString& text)
{
  const auto value = parseJson(text);
  if (!value.isArray()) throw std::invalid_argument("Expected a JSON array");
  return value.toArray();
}
}  // namespace

QString typeName(int type)
{
  switch (type)
  {
    case 0: return QStringLiteral("Not set");
    case 1: return QStringLiteral("Boolean");
    case 2: return QStringLiteral("Integer");
    case 3: return QStringLiteral("Double");
    case 4: return QStringLiteral("String");
    case 5: return QStringLiteral("Byte array");
    case 6: return QStringLiteral("Boolean array");
    case 7: return QStringLiteral("Integer array");
    case 8: return QStringLiteral("Double array");
    case 9: return QStringLiteral("String array");
    default: return QStringLiteral("Unknown");
  }
}

QString valueText(const Value& value)
{
  switch (value.type)
  {
    case 1: return boolText(value.bool_value);
    case 2: return QString::number(static_cast<qlonglong>(value.integer_value));
    case 3: return doubleText(value.double_value);
    case 4: return stringText(QString::fromStdString(value.string_value));
    case 5: return arrayText(value.byte_array_value, [](uint8_t item) { return QString::number(static_cast<int>(item)); });
    case 6: return arrayText(value.bool_array_value, [](bool item) { return boolText(item); });
    case 7: return arrayText(value.integer_array_value, [](int64_t item) { return QString::number(static_cast<qlonglong>(item)); });
    case 8: return arrayText(value.double_array_value, [](double item) { return doubleText(item); });
    case 9: return arrayText(value.string_array_value, [](const std::string& item) { return stringText(QString::fromStdString(item)); });
    default: return QStringLiteral("null");
  }
}

Value parseValue(const QString& text, int type)
{
  Value result;
  result.type = static_cast<uint8_t>(type);
  switch (type)
  {
    case 1: result.bool_value = parseBool(parseJson(text)); break;
    case 2: result.integer_value = parseInteger(text); break;
    case 3: result.double_value = parseDouble(parseJson(text)); break;
    case 4: result.string_value = parseString(parseJson(text)); break;
    case 5:
      for (const auto& token : integerTokens(text))
      {
        const auto item = parseInteger(token);
        if (item < 0 || item > 255) throw std::invalid_argument("Byte array values must be between 0 and 255");
        result.byte_array_value.push_back(static_cast<uint8_t>(item));
      }
      break;
    case 6:
      for (const auto& item : parseArray(text)) result.bool_array_value.push_back(parseBool(item));
      break;
    case 7:
      for (const auto& token : integerTokens(text)) result.integer_array_value.push_back(parseInteger(token));
      break;
    case 8:
      for (const auto& item : parseArray(text)) result.double_array_value.push_back(parseDouble(item));
      break;
    case 9:
      for (const auto& item : parseArray(text)) result.string_array_value.push_back(parseString(item));
      break;
    default: throw std::invalid_argument("Parameter type is not set or is unsupported");
  }
  return result;
}
}  // namespace maki::ros_parameters
