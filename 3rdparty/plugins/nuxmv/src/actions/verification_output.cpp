#include "verification_output.h"

namespace maki::nuxmv
{
namespace
{
std::string_view trim(std::string_view line)
{
  constexpr std::string_view whitespace = " \t\r\n";
  const auto first = line.find_first_not_of(whitespace);
  if (first == std::string_view::npos)
    return {};
  return line.substr(first, line.find_last_not_of(whitespace) - first + 1);
}
}  // namespace

void VerificationOutput::append(std::string_view chunk)
{
  while (!chunk.empty())
  {
    const auto end = chunk.find('\n');
    if (end == std::string_view::npos)
    {
      mPending.append(chunk);
      return;
    }
    mPending.append(chunk.substr(0, end));
    parseLine(mPending);
    mPending.clear();
    chunk.remove_prefix(end + 1);
  }
}

void VerificationOutput::finish()
{
  parseLine(mPending);
  mPending.clear();
}

void VerificationOutput::parseLine(std::string_view line)
{
  line = trim(line);
  if (!line.starts_with("-- specification ") && !line.starts_with("-- invariant ") && !line.starts_with("-- as demonstrated by"))
    return;

  if (line.ends_with(" is true"))
    ++mPassed;
  else if (line.ends_with(" is false"))
    ++mFailed;
  else if (line.starts_with("-- as demonstrated by"))
    ++mFailed;
}

bool isPropertyDeclaration(std::string_view line)
{
  line = trim(line);
  const auto end = line.find_first_of(" \t");
  const auto keyword = line.substr(0, end);
  return keyword == "LTLSPEC" || keyword == "CTLSPEC" || keyword == "INVARSPEC" || keyword == "SPEC";
}
}  // namespace maki::nuxmv
