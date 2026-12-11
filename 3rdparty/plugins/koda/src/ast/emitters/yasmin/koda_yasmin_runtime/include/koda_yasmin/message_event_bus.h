#pragma once

#include <atomic>
#include <chrono>
#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "koda_yasmin/data_binding.h"

namespace koda::yasmin_runtime
{
// An event belongs to a specific capability INSTANCE and a specific resolved
// KODA event symbol. A capability name alone is not sufficiently precise.
struct EventKey
{
  std::uint32_t receiver = 0;
  std::uint32_t event = 0;
  auto operator<=>(const EventKey&) const = default;
};

struct MessageEvent
{
  EventKey key;
  // Optional event arguments: keys are the KODA event argument names.
  // The publisher must hand over an immutable snapshot, not a mutable ROS buffer.
  BlackboardPtr payload;
  std::chrono::steady_clock::time_point occurredAt = std::chrono::steady_clock::now();
};

// A subscription is active only during an operation invocation. publish()
// merely queues a notification in the subscribing operation; it must never
// directly trigger or abort a state on a ROS callback thread.
class MessageEventBus
{
  struct Listener;
  struct Shared;
public:
  using Callback = std::function<void(const MessageEvent&)>;
  class Subscription
  {
  public:
    Subscription() = default;
    ~Subscription() { reset(); }
    Subscription(Subscription&& other) noexcept { *this = std::move(other); }
    Subscription& operator=(Subscription&& other) noexcept;
    Subscription(const Subscription&) = delete;
    Subscription& operator=(const Subscription&) = delete;
    void reset() noexcept;
  private:
    friend class MessageEventBus;
    Subscription(std::weak_ptr<Shared> shared, EventKey key,
                 std::uint64_t id, std::shared_ptr<Listener> listener)
      : mShared(std::move(shared)), mKey(key), mId(id), mListener(std::move(listener)) {}
    std::weak_ptr<Shared> mShared;
    EventKey mKey;
    std::uint64_t mId = 0;
    std::shared_ptr<Listener> mListener;
  };

  MessageEventBus();
  Subscription subscribe(EventKey key, Callback callback);
  void publish(MessageEvent event) const;

private:
  struct Listener
  {
    explicit Listener(Callback cb) : callback(std::move(cb)) {}
    std::atomic<bool> active{true};
    Callback callback;
  };
  struct Shared
  {
    std::mutex mutex;
    std::uint64_t nextId = 1;
    std::map<EventKey, std::map<std::uint64_t, std::weak_ptr<Listener>>> subscribers;
  };
  std::shared_ptr<Shared> mShared;
};
} // namespace koda::yasmin_runtime
