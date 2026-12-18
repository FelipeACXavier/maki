#pragma once

#include <cstdint>
#include <format>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

namespace maki
{
enum class LogLevel
{
  Trace,
  Debug,
  Info,
  Warning,
  Error
};

// Everything in the record owns its data. No source_location or string_view
// from a dynamically loaded library is retained by the host.
struct LogRecord
{
  LogLevel level;
  std::string message;
  std::string file;
  std::string function;
  std::uint_least32_t line;
};

// The default argument captures the plugin's call site through implicit
// conversion, rather than the line inside ILogger::info().
struct LogMessage
{
  LogMessage(const char* message, std::source_location location = std::source_location::current());
  LogMessage(std::string message, std::source_location location = std::source_location::current());
  LogMessage(std::string_view message, std::source_location location = std::source_location::current());

  // Accept QString and similar types without coupling ILogger to Qt.
  template <typename T>
    requires requires(const T& value) { std::string(value.toStdString()); }
  LogMessage(const T& message, std::source_location location = std::source_location::current())
      : LogMessage(std::string(message.toStdString()), location)
  {
  }

  std::string text;
  std::source_location location;
};

class ILogger
{
public:
  virtual ~ILogger() = default;

  template <typename... Args>
  void trace(LogMessage message, Args&&... args)
  {
    log(LogLevel::Trace, std::move(message), std::forward<Args>(args)...);
  }

  template <typename... Args>
  void debug(LogMessage message, Args&&... args)
  {
    log(LogLevel::Debug, std::move(message), std::forward<Args>(args)...);
  }

  template <typename... Args>
  void info(LogMessage message, Args&&... args)
  {
    log(LogLevel::Info, std::move(message), std::forward<Args>(args)...);
  }

  template <typename... Args>
  void warning(LogMessage message, Args&&... args)
  {
    log(LogLevel::Warning, std::move(message), std::forward<Args>(args)...);
  }

  template <typename... Args>
  void error(LogMessage message, Args&&... args)
  {
    log(LogLevel::Error, std::move(message), std::forward<Args>(args)...);
  }

  template <typename... Args>
  void log(LogLevel level, LogMessage message, Args&&... args)
  {
    if constexpr (sizeof...(Args) == 0)
    {
      // Plain messages may contain literal braces, e.g. JSON output.
      submit(level, message.location, std::move(message.text));
    }
    else
    {
      try
      {
        auto formatted = format(message.text, normalize(std::forward<Args>(args))...);
        submit(level, message.location, std::move(formatted));
      }
      catch (const std::format_error& error)
      {
        submit(LogLevel::Error, message.location,
               "Invalid log format: " + message.text + " (" + error.what() + ")");
      }
    }
  }

protected:
  // The host provides one implementation per plugin.
  virtual void write(LogRecord record) = 0;

private:
  void submit(LogLevel level, std::source_location location, std::string message);

  template <typename T>
  static decltype(auto) normalize(T&& value)
  {
    if constexpr (requires { std::string(value.toStdString()); })
      return std::string(value.toStdString());
    else if constexpr (requires { std::string(value.toString().toStdString()); })
      return std::string(value.toString().toStdString());
    else
      return std::forward<T>(value);
  }

  template <typename... Args>
  static std::string format(std::string_view pattern, Args&&... args)
  {
    // Named arguments are lvalues; normalized temporaries live for this call.
    return std::vformat(pattern, std::make_format_args(args...));
  }
};
}  // namespace maki
