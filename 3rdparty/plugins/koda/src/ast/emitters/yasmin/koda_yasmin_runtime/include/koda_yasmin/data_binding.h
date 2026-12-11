#pragma once

#include <functional>
#include <string>
#include <utility>
#include <yasmin/blackboard.hpp>

namespace koda::yasmin_runtime
{
using BlackboardPtr = yasmin::Blackboard::SharedPtr;
using Predicate = std::function<bool(const BlackboardPtr&)>;
using DataBinding = std::function<void(const BlackboardPtr&, const BlackboardPtr&)>;

template <class T>
DataBinding inputValue(const std::string& childKey, std::function<T(const BlackboardPtr&)> expression)
{
  return [childKey, expression = std::move(expression)](const BlackboardPtr& parent, const BlackboardPtr& child) {
    child->set<T>(childKey, expression(parent));
  };
}

template <class T>
DataBinding outputValue(const std::string& childKey, const std::string& parentKey)
{
  return [childKey, parentKey](const BlackboardPtr& child, const BlackboardPtr& parent) {
    parent->set<T>(parentKey, child->get<T>(childKey));
  };
}

} // namespace koda::yasmin_runtime
