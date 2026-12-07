#include "trace/serializer.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QString>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "logging.h"

namespace maki
{
namespace trace
{
namespace json
{
const auto REFERENCE_FIELDS = {
  std::pair{"domain", &Reference::domain}, std::pair{"artifactId", &Reference::artifactId}, std::pair{"kind", &Reference::kind},
  std::pair{"id", &Reference::id},         std::pair{"scope", &Reference::scope},
};

QJsonObject encodeReference(const Reference& r)
{
  QJsonObject toReturn;
  for (const auto& [field, member] : REFERENCE_FIELDS)
    toReturn[field] = QString::fromStdString(r.*member);

  return toReturn;
}

Result<std::string> readString(const QJsonObject& obj, const QString& key)
{
  const auto value = obj.value(key);
  if (!value.isString())
    return Result<std::string>::Failed("Expected string field: {}", key);

  return value.toString().toStdString();
}

Result<QJsonArray> readArray(const QJsonObject& obj, const char* key)
{
  const auto value = obj.value(QString::fromLatin1(key));
  if (!value.isArray())
    return Result<QJsonArray>::Failed("Expected array field: {}", key);

  return value.toArray();
}

Result<Reference> decodeReference(const QJsonValue& value)
{
  if (!value.isObject())
    return Result<Reference>::Failed("Expected trace reference object");

  const auto obj = value.toObject();
  Reference toReturn;
  for (const auto& [field, member] : REFERENCE_FIELDS)
    ASSIGN_OR_RETURN_ON_FAILURE_AS(toReturn.*member, json::readString(obj, field), Reference);

  return toReturn;
}

Result<LinkRole> decodeRole(const QJsonObject& object)
{
  std::string role;
  ASSIGN_OR_RETURN_ON_FAILURE_AS(role, json::readString(object, "role"), LinkRole);

  if (role == "provenance")
    return LinkRole::Provenance;
  if (role == "association")
    return LinkRole::Association;

  return Result<LinkRole>::Failed("Unknown trace link role: {}", role);
}

Result<Link> decodeLink(const QJsonValue& value)
{
  if (!value.isObject())
    return Result<Link>::Failed("Expected trace link object");

  const auto obj = value.toObject();
  Link toReturn;

  ASSIGN_OR_RETURN_ON_FAILURE_AS(toReturn.source, json::decodeReference(obj.value("source")), Link);
  ASSIGN_OR_RETURN_ON_FAILURE_AS(toReturn.target, json::decodeReference(obj.value("target")), Link);
  ASSIGN_OR_RETURN_ON_FAILURE_AS(toReturn.role, json::decodeRole(obj), Link);

  return toReturn;
}

}  // namespace json

Result<std::string> toJson(const Mapping& mapping)
{
  QJsonArray refs, links;
  for (const auto& r : mapping.references())
    refs.append(json::encodeReference(r));

  for (const auto& l : mapping.links())
  {
    links.append(QJsonObject{
      {"source", json::encodeReference(l.source)},
      {"target", json::encodeReference(l.target)},
      {"relation", QString::fromStdString(l.relation)},
      {"role", l.role == LinkRole::Provenance ? "provenance" : "association"},
    });
  }

  const QJsonObject obj{
    {"schemaVersion", static_cast<qint64>(Mapping::SchemaVersion)},
    {"id", QString::fromStdString(mapping.id())},
    {"producerId", QString::fromStdString(mapping.producerId())},
    {"references", refs},
    {"links", links},
  };

  return QJsonDocument(obj).toJson(QJsonDocument::Compact).toStdString();
}

Result<Mapping> fromJson(const std::string_view& input)
{
  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(QByteArray(input.data(), static_cast<qsizetype>(input.size())), &error);
  if (error.error != QJsonParseError::NoError)
    return Result<Mapping>::Failed("Invalid trace mapping JSON: {}", error.errorString().toStdString());
  if (!document.isObject())
    return Result<Mapping>::Failed("Expected trace mapping object");

  const auto obj = document.object();
  const auto version = obj.value("schemaVersion");
  if (!version.isDouble() || version.toDouble() != Mapping::SchemaVersion)
    return Result<Mapping>::Failed("Unsupported trace mapping schema version");

  std::string id, producerId;
  QJsonArray references, links;
  ASSIGN_OR_RETURN_ON_FAILURE_AS(id, json::readString(obj, "id"), Mapping);
  ASSIGN_OR_RETURN_ON_FAILURE_AS(producerId, json::readString(obj, "producerId"), Mapping);
  ASSIGN_OR_RETURN_ON_FAILURE_AS(references, json::readArray(obj, "references"), Mapping);
  ASSIGN_OR_RETURN_ON_FAILURE_AS(links, json::readArray(obj, "links"), Mapping);

  Mapping mapping(id, producerId);
  for (const auto& r : references)
  {
    Reference ref;
    ASSIGN_OR_RETURN_ON_FAILURE_AS(ref, json::decodeReference(r), Mapping);
    mapping.addReference(ref);
  }

  for (const auto& v : links)
  {
    Link link;
    ASSIGN_OR_RETURN_ON_FAILURE_AS(link, json::decodeLink(v), Mapping);
    mapping.addLink(link);
  }

  return mapping;
}

VoidResult saveMapping(const Mapping& mapping, const std::filesystem::path& path)
{
  std::string json;
  ASSIGN_OR_RETURN_ON_FAILURE(json, toJson(mapping));

  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.exceptions(std::ios::failbit | std::ios::badbit);
  output.write(json.data(), static_cast<std::streamsize>(json.size()));
  output.close();

  return VoidResult();
}

Result<Mapping> loadMapping(const std::filesystem::path& path)
{
  std::ifstream input(path, std::ios::binary);
  if (!input)
    return Result<Mapping>::Failed("Cannot open trace mapping: {}", path.string());

  input.exceptions(std::ios::badbit);
  std::ostringstream data;
  data << input.rdbuf();
  return fromJson(data.str());
}
}  // namespace trace
}  // namespace maki
