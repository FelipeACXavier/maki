#pragma once

#include <QModelIndex>
#include <QString>

#define UNUSED_RETURN(VALUE) static_cast<void>(VALUE)

namespace maki
{
template <typename Container>
std::vector<int> sortedRows(const Container& table, bool reverse = true)
{
  if (!table)
    return {};

  const auto selectedRows = table->selectionModel()->selectedRows();
  if (selectedRows.empty())
    return {};

  std::vector<int> rows;
  rows.reserve(selectedRows.size());
  std::transform(selectedRows.cbegin(), selectedRows.cend(), std::back_inserter(rows), [](const QModelIndex& index) { return index.row(); });
  if (reverse)
    std::sort(rows.begin(), rows.end(), std::greater<int>());
  else
    std::sort(rows.begin(), rows.end(), std::less<int>());

  // Avoid applying the action multiple times to the same row.
  rows.erase(std::unique(rows.begin(), rows.end()), rows.end());

  return rows;
}

template <typename Container, typename Func>
bool applyOnSortedTable(const Container& table, Func&& action)
{
  std::vector<int> rows = sortedRows(table);
  if (rows.empty())
    return false;

  for (const int row : rows)
  {
    if (row < 0 || row >= table->rowCount())
      continue;

    std::invoke(action, row);
  }

  return true;
}

template <typename Container, typename Func>
auto findIf(Container& container, Func&& predicate) -> std::optional<typename Container::value_type>
{
  const auto it = std::find_if(std::begin(container), std::end(container), std::forward<Func>(predicate));
  if (it == std::cend(container))
    return std::nullopt;

  return *it;
}

template <typename Container, typename Func>
auto findIf(const Container& container, Func&& predicate) -> std::optional<typename Container::value_type>
{
  const auto it = std::find_if(std::cbegin(container), std::cend(container), std::forward<Func>(predicate));
  if (it == std::cend(container))
    return std::nullopt;

  return *it;
}

template <typename Container, typename Func>
auto findDistanceIf(const Container& container, Func&& predicate) -> int
{
  const auto it = std::find_if(std::cbegin(container), std::cend(container), std::forward<Func>(predicate));
  if (it == std::cend(container))
    return -1;

  return std::distance(std::cbegin(container), it);
}

template <typename Container, typename Func>
auto findIfRef(Container& container, Func&& predicate) -> typename Container::value_type*
{
  const auto it = std::find_if(std::begin(container), std::end(container), std::forward<Func>(predicate));
  return it != std::end(container) ? std::addressof(*it) : nullptr;
}

template <typename Container, typename Func>
auto findIfPtr(const Container& container, Func&& predicate) -> typename Container::value_type
{
  static_assert(std::is_pointer_v<typename Container::value_type>, "findIfPtr requires a container of pointers");
  const auto it = std::find_if(std::cbegin(container), std::cend(container), std::forward<Func>(predicate));
  return it != std::cend(container) ? *it : nullptr;
}

template <typename Container, typename Projection, typename Value>
auto findBy(const Container& container, Projection&& projection, const Value& value) -> std::optional<typename Container::value_type>
{
  return findIf(container, [&](const auto& item) { return std::invoke(projection, item) == value; });
}

template <typename Container, typename Value, typename Projection>
auto findByRef(Container& container, Projection&& projection, const Value& value) -> typename Container::value_type*
{
  auto it = std::find_if(std::begin(container), std::end(container), [&](const auto& item) { return std::invoke(projection, item) == value; });

  return it != std::end(container) ? std::addressof(*it) : nullptr;
}

template <class T, typename Container, typename Func>
T countIf(const Container& container, Func&& predicate)
{
  return std::count_if(std::cbegin(container), std::cend(container), std::forward<Func>(predicate));
}

template <class T, typename Container, typename Func>
T accumulate(const Container& container, Func&& predicate)
{
  return std::accumulate(std::cbegin(container), std::cend(container), T{}, std::forward<Func>(predicate));
}

template <typename Container, typename Func>
bool anyOf(const Container& container, Func&& predicate)
{
  return std::any_of(std::cbegin(container), std::cend(container), std::forward<Func>(predicate));
}

template <typename Container1, typename Container2, typename Func>
void transform(const Container1& source, Container2& destination, Func&& predicate)
{
  std::transform(cbegin(source), cend(source), std::back_inserter(destination), std::forward<Func>(predicate));
}

template <typename T>
struct IsSharedPtr : std::false_type
{
};

template <typename T>
struct IsSharedPtr<std::shared_ptr<T>> : std::true_type
{
};

template <typename Container, typename Func>
auto takeIf(Container& container, Func&& predicate) -> typename Container::value_type
{
  using Value = typename Container::value_type;
  static_assert(IsSharedPtr<Value>::value, "takeIf requires a container of shared_ptrs");
  auto it = std::find_if(container.begin(), container.end(), std::forward<Func>(predicate));
  if (it == container.end())
    return nullptr;

  // Transfer ownership from the container into the result.
  auto result = std::move(*it);

  // Remove the empty entry.
  container.erase(it);

  return result;
}

template <typename Container, typename Func>
void removeIf(Container& container, Func&& predicate)
{
  container.erase(std::remove_if(container.begin(), container.end(), std::forward<Func>(predicate)));
}

inline bool isInt(const QString& value)
{
  bool ok = false;
  UNUSED_RETURN(value.toInt(&ok));
  return ok;
}

inline bool isUInt(const QString& value)
{
  bool ok = false;
  UNUSED_RETURN(value.toUInt(&ok));
  return ok;
}

inline bool isDouble(const QString& value)
{
  bool ok = false;
  UNUSED_RETURN(value.toDouble(&ok));
  return ok;
}

}  // namespace maki
