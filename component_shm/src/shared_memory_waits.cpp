// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include "component_shm/shared_memory.hpp"

namespace component_shm
{

const char * WaitCancelled::what() const noexcept
{
  return "component_shm key wait was cancelled";
}

struct SharedMemory::PendingWait
{
  std::promise<void> completion;
  WaitHandle future = std::make_shared<const WaitFuture>(completion.get_future().share());

  void cancel() noexcept
  {
    try {
      completion.set_exception(std::make_exception_ptr(WaitCancelled{}));
    } catch (...) {
      // If completion fails, destroying this provider still signals broken_promise.
      // Consumers own the future separately, so they cannot retain this promise.
    }
  }
};

namespace
{
WaitHandle readyWaitHandle()
{
  // Availability has no payload or key-specific state; ready handles can be reused.
  static const WaitHandle ready = []() {
      std::promise<void> completion;
      auto future = std::make_shared<const WaitFuture>(completion.get_future().share());
      completion.set_value();
      return future;
    }();
  return ready;
}
}  // namespace

SharedMemory::~SharedMemory()
{
  cancelAllWaits();
}

WaitHandle SharedMemory::registerWait(const std::string & key, WaitMode mode) const
{
  std::unique_lock<std::shared_mutex> lock(mutex_);
  if (mode == WaitMode::Available && storage_.find(key) != storage_.end()) {
    return readyWaitHandle();
  }

  const auto it = pending_.find(key);
  if (it != pending_.end()) {
    return it->second->future;
  }

  auto pending = std::make_shared<PendingWait>();
  auto future = pending->future;
  pending_.emplace(key, std::move(pending));
  return future;
}

WaitHandle SharedMemory::waitForAsync(const std::string & key) const
{
  return registerWait(key, WaitMode::Available);
}

WaitHandle SharedMemory::waitForChangeAsync(const std::string & key) const
{
  return registerWait(key, WaitMode::NextWrite);
}

bool SharedMemory::waitUntilReady(const WaitHandle & handle, std::chrono::nanoseconds timeout)
{
  // Each blocking consumer uses its own shared_future object with the same result state.
  const auto future = *handle;
  if (timeout == std::chrono::nanoseconds::max()) {
    future.wait();
  } else if (future.wait_for(timeout) != std::future_status::ready) {
    return false;
  }
  try {
    future.get();
    return true;
  } catch (const WaitCancelled &) {
    return false;
  }
}

bool SharedMemory::waitFor(const std::string & key, std::chrono::nanoseconds timeout) const
{
  return waitUntilReady(waitForAsync(key), timeout);
}

bool SharedMemory::waitForChange(const std::string & key, std::chrono::nanoseconds timeout) const
{
  return waitUntilReady(waitForChangeAsync(key), timeout);
}

SharedMemory::PendingWaitPtr SharedMemory::takePendingWaitLocked(const std::string & key)
{
  const auto it = pending_.find(key);
  if (it == pending_.end()) {
    return nullptr;
  }
  auto pending = std::move(it->second);
  pending_.erase(it);
  return pending;
}

void SharedMemory::completeWait(PendingWaitPtr pending)
{
  if (pending) {
    pending->completion.set_value();
  }
}

bool SharedMemory::cancelWaits(const std::string & key)
{
  PendingWaitPtr pending;
  {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    pending = takePendingWaitLocked(key);
  }
  if (!pending) {
    return false;
  }
  pending->cancel();
  return true;
}

std::size_t SharedMemory::cancelAllWaits()
{
  std::unordered_map<std::string, PendingWaitPtr> cancelled;
  {
    std::unique_lock<std::shared_mutex> lock(mutex_);
    cancelled.swap(pending_);
  }
  for (const auto & entry : cancelled) {
    entry.second->cancel();
  }
  return cancelled.size();
}

}  // namespace component_shm
