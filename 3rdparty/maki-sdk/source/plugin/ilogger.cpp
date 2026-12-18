#include "plugin/ilogger.h"

namespace maki
{
LogMessage::LogMessage(const char* message, std::source_location location)
    : LogMessage(std::string(message ? message : ""), location)
{
}

LogMessage::LogMessage(std::string message, std::source_location location)
    : text(std::move(message))
    , location(location)
{
}

LogMessage::LogMessage(std::string_view message, std::source_location location)
    : LogMessage(std::string(message), location)
{
}

void ILogger::submit(LogLevel level, std::source_location location, std::string message)
{
  write(LogRecord{level, std::move(message), location.file_name(), location.function_name(), location.line()});
}
}  // namespace maki
