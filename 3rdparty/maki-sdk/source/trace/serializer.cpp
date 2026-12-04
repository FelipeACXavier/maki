#include "trace/serializer.h"

#include <boost/json.hpp>
#ifdef TRACEABILITY_EMBED_BOOST_JSON
#include <boost/json/src.hpp>
#endif
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace maki
{
namespace trace
{
namespace
{
namespace json = boost::json;

json::object encodeReference(const Reference& r)
{
  return {{"domain", r.domain}, {"artifactId", r.artifactId}, {"kind", r.kind}, {"id", r.id}, {"scope", r.scope}};
}

std::string readString(const json::object& obj, const char* key)
{
  const auto& text = obj.at(key).as_string();
  return {text.data(), text.size()};
}

Reference decodeReference(const json::value& value)
{
  const auto& obj = value.as_object();
  return {readString(obj, "domain"), readString(obj, "artifactId"), readString(obj, "kind"), readString(obj, "id"), readString(obj, "scope")};
}

LinkRole decodeRole(const std::string& value)
{
  if (value == "provenance")
    return LinkRole::Provenance;
  if (value == "association")
    return LinkRole::Association;
  throw std::invalid_argument("Unknown trace link role: " + value);
}
}  // namespace

std::string toJson(const Mapping& mapping)
{
  json::array refs, links;
  for (const auto& r : mapping.references())
    refs.push_back(encodeReference(r));
  for (const auto& l : mapping.links())
    links.push_back(json::object{{"source", encodeReference(l.source)},
                                 {"target", encodeReference(l.target)},
                                 {"relation", l.relation},
                                 {"role", l.role == LinkRole::Provenance ? "provenance" : "association"}});
  return json::serialize(json::object{{"schemaVersion", Mapping::SchemaVersion},
                                      {"id", mapping.id()},
                                      {"producerId", mapping.producerId()},
                                      {"references", std::move(refs)},
                                      {"links", std::move(links)}});
}

Mapping fromJson(std::string_view input)
{
  const auto parsed = json::parse(json::string_view(input.data(), input.size()));
  const auto& obj = parsed.as_object();
  if (obj.at("schemaVersion").as_int64() != Mapping::SchemaVersion)
    throw std::invalid_argument("Unsupported trace mapping schema version");
  Mapping mapping(readString(obj, "id"), readString(obj, "producerId"));
  for (const auto& r : obj.at("references").as_array())
    mapping.addReference(decodeReference(r));
  for (const auto& v : obj.at("links").as_array())
  {
    const auto& l = v.as_object();
    mapping.addLink(decodeReference(l.at("source")), decodeReference(l.at("target")), readString(l, "relation"), decodeRole(readString(l, "role")));
  }
  return mapping;
}

void saveMapping(const Mapping& mapping, const std::filesystem::path& path)
{
  const auto json = toJson(mapping);
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  output.exceptions(std::ios::failbit | std::ios::badbit);
  output.write(json.data(), static_cast<std::streamsize>(json.size()));
  output.close();
}

Mapping loadMapping(const std::filesystem::path& path)
{
  std::ifstream input(path, std::ios::binary);
  if (!input)
    throw std::runtime_error("Cannot open trace mapping: " + path.string());
  input.exceptions(std::ios::badbit);
  std::ostringstream data;
  data << input.rdbuf();
  return fromJson(data.str());
}
}  // namespace trace
}  // namespace maki