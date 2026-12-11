#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace maki::nuxmv
{
// Parse complete property verdict lines, independently of QProcess chunk boundaries.
// No trace data is retained. The pipeline still receives the original output.
class VerificationOutput
{
public:
  void append(std::string_view chunk);
  void finish();
  std::size_t passed() const { return mPassed; }
  std::size_t failed() const { return mFailed; }

private:
  void parseLine(std::string_view line);

  std::string mPending;
  std::size_t mPassed = 0;
  std::size_t mFailed = 0;
};

// The KODA emitter writes one LTLSPEC/CTLSPEC/INVARSPEC declaration per line.
bool isPropertyDeclaration(std::string_view line);
}  // namespace maki::nuxmv
