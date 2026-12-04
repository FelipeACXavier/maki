#pragma once
#include <filesystem>
#include <string_view>

#include "trace/mapping.h"

namespace maki
{
namespace trace
{
std::string toJson(const Mapping& mapping);
Mapping fromJson(std::string_view json);
void saveMapping(const Mapping& mapping, const std::filesystem::path& path);
Mapping loadMapping(const std::filesystem::path& path);
}  // namespace trace
}  // namespace maki