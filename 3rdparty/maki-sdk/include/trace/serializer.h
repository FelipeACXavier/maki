#pragma once
#include <filesystem>
#include <string_view>

#include "result.h"
#include "trace/mapping.h"

namespace maki
{
namespace trace
{
Result<std::string> toJson(const Mapping& mapping);
Result<Mapping> fromJson(const std::string_view& json);
VoidResult saveMapping(const Mapping& mapping, const std::filesystem::path& path);
Result<Mapping> loadMapping(const std::filesystem::path& path);
}  // namespace trace
}  // namespace maki