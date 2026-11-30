// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#ifndef COMPONENT_SHM__SHARED_MEMORY_HPP_
#define COMPONENT_SHM__SHARED_MEMORY_HPP_

#include <cstddef>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <typeindex>
#include <typeinfo>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "component_shm/wait.hpp"

namespace component_shm
{

/// @brief Thread-safe, type-erased data registry for ROS 2 components in one process.
class SharedMemory
{
  struct PendingWait;
  using PendingWaitPtr = std::shared_ptr<PendingWait>;

public:
  SharedMemory() = default;
  /// @brief Cancel outstanding requests without retaining the registry through wait handles.
  ~SharedMemory();

  /// @brief Return the process-global shared registry instance.
  static std::shared_ptr<SharedMemory> instance();

  /// @brief Store value under key, replacing any existing entry at that key.
  template<typename T>
  void set(const std::string & key, T value)
  {
    using StoredType = std::decay_t<T>;

    PendingWaitPtr pending;
    {
      std::unique_lock<std::shared_mutex> lock(mutex_);
      storage_.insert_or_assign(
        key,
        Entry{
          std::make_shared<StoredType>(std::move(value)),
          std::type_index(typeid(StoredType))});
      pending = takePendingWaitLocked(key);
    }
    completeWait(std::move(pending));
  }

  /// @brief Store a non-null shared object under key while preserving shared ownership.
  template<typename T>
  void setShared(const std::string & key, std::shared_ptr<T> value)
  {
    if (!value) {
      throw std::invalid_argument("component_shm::SharedMemory::setShared received nullptr");
    }

    using StoredType = std::remove_cv_t<T>;

    PendingWaitPtr pending;
    {
      std::unique_lock<std::shared_mutex> lock(mutex_);
      storage_.insert_or_assign(
        key,
        Entry{std::static_pointer_cast<void>(value), std::type_index(typeid(StoredType))});
      pending = takePendingWaitLocked(key);
    }
    completeWait(std::move(pending));
  }

  /// @brief Return an existing object or construct it once from forwarded arguments.
  /// A different stored type throws std::bad_cast without replacing the entry.
  /// Construction holds the registry lock; constructors must not reenter this registry.
  /// Constructor or insertion failures leave a missing key absent.
  template<typename T, typename ... Args>
  std::shared_ptr<T> getOrCreate(const std::string & key, Args && ... args)
  {
    using StoredType = std::remove_cv_t<T>;

    PendingWaitPtr pending;
    std::shared_ptr<StoredType> value;
    {
      std::unique_lock<std::shared_mutex> lock(mutex_);
      const auto it = storage_.find(key);
      if (it != storage_.end()) {
        if (it->second.type != std::type_index(typeid(StoredType))) {
          throw std::bad_cast();
        }
        return std::static_pointer_cast<T>(it->second.data);
      }

      value = std::make_shared<StoredType>(std::forward<Args>(args)...);
      storage_.emplace(key, Entry{value, std::type_index(typeid(StoredType))});
      pending = takePendingWaitLocked(key);
    }
    completeWait(std::move(pending));
    return value;
  }

  /// @brief Get the value stored under key, throwing for missing keys or type mismatches.
  template<typename T>
  std::shared_ptr<T> get(const std::string & key) const
  {
    using StoredType = std::remove_cv_t<T>;

    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto it = storage_.find(key);
    if (it == storage_.end()) {
      throw std::out_of_range("component_shm key not found: " + key);
    }
    if (it->second.type != std::type_index(typeid(StoredType))) {
      throw std::bad_cast();
    }
    return std::static_pointer_cast<T>(it->second.data);
  }

  /// @brief Get the value stored under key, or nullptr for missing keys or type mismatches.
  template<typename T>
  std::shared_ptr<T> tryGet(const std::string & key) const
  {
    using StoredType = std::remove_cv_t<T>;

    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto it = storage_.find(key);
    if (it == storage_.end() || it->second.type != std::type_index(typeid(StoredType))) {
      return nullptr;
    }
    return std::static_pointer_cast<T>(it->second.data);
  }

  /// @brief Return true if any entry exists at key.
  bool contains(const std::string & key) const;

  /// @brief Return the number of entries in the registry.
  std::size_t size() const;

  /// @brief Return true if the registry has no entries.
  bool empty() const;

  /// @brief Return a snapshot of all keys in unspecified order.
  std::vector<std::string> keys() const;

  /// @brief Return true if key exists and the stored type exactly matches T.
  template<typename T>
  bool containsTyped(const std::string & key) const
  {
    using StoredType = std::remove_cv_t<T>;

    std::shared_lock<std::shared_mutex> lock(mutex_);
    const auto it = storage_.find(key);
    return it != storage_.end() && it->second.type == std::type_index(typeid(StoredType));
  }

  /// @brief Wait for an existing key or its next publication, without fetching its value.
  /// Return false on timeout/cancellation. Timeouts do not cancel shared requests.
  /// max() waits indefinitely; nonpositive durations only check readiness.
  bool waitFor(
    const std::string & key,
    std::chrono::nanoseconds timeout = std::chrono::nanoseconds::max()) const;

  /// @brief Return an already-ready future for an existing key, otherwise share a pending wait.
  /// Call get() after readiness to distinguish success from cancellation. No type is checked.
  WaitHandle waitForAsync(const std::string & key) const;

  /// @brief Wait for the next successful publication after registration, even for an existing key.
  /// Identical writes count; remove/clear and in-place mutations do not. Timeout rules match waitFor.
  bool waitForChange(
    const std::string & key,
    std::chrono::nanoseconds timeout = std::chrono::nanoseconds::max()) const;

  /// @brief Share a notification for the next successful write, regardless of current existence.
  WaitHandle waitForChangeAsync(const std::string & key) const;

  /// @brief Cancel a key's pending request for all its consumers, leaving stored data unchanged.
  /// Return whether a request was detached. Later waits may register a new request.
  bool cancelWaits(const std::string & key);

  /// @brief Cancel all currently pending requests and return the number of affected keys.
  std::size_t cancelAllWaits();

  /// @brief Remove key if it exists, leaving pending waits unchanged.
  void remove(const std::string & key);

  /// @brief Remove every stored entry, leaving pending waits unchanged.
  void clear();

private:
  enum class WaitMode {Available, NextWrite};

  WaitHandle registerWait(const std::string & key, WaitMode mode) const;
  static bool waitUntilReady(const WaitHandle & handle, std::chrono::nanoseconds timeout);
  // Caller holds mutex_. Detaching prevents a later completion from erasing a newer request.
  PendingWaitPtr takePendingWaitLocked(const std::string & key);
  // Promise completion always happens after releasing mutex_.
  static void completeWait(PendingWaitPtr pending);

  /// @brief Type-erased storage plus runtime type metadata used for checked casts.
  struct Entry
  {
    std::shared_ptr<void> data;
    std::type_index type;
  };

  std::unordered_map<std::string, Entry> storage_;
  // Registration is logically read-only; handles contain neither payloads nor registry ownership.
  mutable std::unordered_map<std::string, PendingWaitPtr> pending_;
  mutable std::shared_mutex mutex_;
};

}  // namespace component_shm

#endif  // COMPONENT_SHM__SHARED_MEMORY_HPP_
