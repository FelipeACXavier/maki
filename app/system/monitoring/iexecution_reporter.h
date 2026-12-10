#pragma once

#include "execution_event.h"

namespace maki
{

class IExecutionReporter
{
public:
  virtual ~IExecutionReporter() = default;

  virtual void report(const ExecutionEvent& event) = 0;
};

class NullExecutionReporter final : public IExecutionReporter
{
public:
  void report(const ExecutionEvent&) override
  {
  }
};

}  // namespace maki
