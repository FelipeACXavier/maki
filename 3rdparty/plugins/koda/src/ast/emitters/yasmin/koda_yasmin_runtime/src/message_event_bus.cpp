#include "koda_yasmin/message_event_bus.h"
#include <stdexcept>

namespace koda::yasmin_runtime
{
MessageEventBus::MessageEventBus() : mShared(std::make_shared<Shared>()) {}

MessageEventBus::Subscription& MessageEventBus::Subscription::operator=(Subscription&& other) noexcept
{
  if (this != &other)
  {
    reset();
    mShared = std::move(other.mShared);
    mKey = other.mKey;
    mId = std::exchange(other.mId, 0);
    mListener = std::move(other.mListener);
  }
  return *this;
}

void MessageEventBus::Subscription::reset() noexcept
{
  if (!mListener) return;
  mListener->active.store(false, std::memory_order_release);
  if (auto shared = mShared.lock())
  {
    std::lock_guard lock(shared->mutex);
    auto entry = shared->subscribers.find(mKey);
    if (entry != shared->subscribers.end())
    {
      entry->second.erase(mId);
      if (entry->second.empty()) shared->subscribers.erase(entry);
    }
  }
  mListener.reset();
  mId = 0;
}

MessageEventBus::Subscription MessageEventBus::subscribe(EventKey key, Callback callback)
{
  if (!callback) throw std::invalid_argument("MessageEventBus subscription requires a callback");
  auto listener = std::make_shared<Listener>(std::move(callback));
  std::lock_guard lock(mShared->mutex);
  const auto id = mShared->nextId++;
  mShared->subscribers[key][id] = listener;
  return Subscription{mShared, key, id, std::move(listener)};
}

void MessageEventBus::publish(MessageEvent event) const
{
  std::vector<std::shared_ptr<Listener>> listeners;
  {
    std::lock_guard lock(mShared->mutex);
    if (auto entry = mShared->subscribers.find(event.key); entry != mShared->subscribers.end())
      for (const auto& [id, weak] : entry->second)
      {
        (void)id;
        if (auto listener = weak.lock()) listeners.push_back(std::move(listener));
      }
  }
  // No bus lock is held during callbacks. In particular, subscriber callbacks
  // must not directly invoke IOperation::trigger/abort/reset.
  for (const auto& listener : listeners)
    if (listener->active.load(std::memory_order_acquire))
      listener->callback(event);
}
} // namespace koda::yasmin_runtime
