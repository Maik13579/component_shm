// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#ifndef COMPONENT_SHM__SHM_VIEW_HPP_
#define COMPONENT_SHM__SHM_VIEW_HPP_

#include <cstddef>
#include <memory>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "component_shm/shared_memory.hpp"

namespace component_shm
{

/// @brief Per-component access view that resolves local keys before registry access.
class ShmView
{
public:
  /// @brief Create a view over shm, defaulting to the process-global SharedMemory.
  explicit ShmView(std::shared_ptr<SharedMemory> shm = SharedMemory::instance());

  /// @brief Create a view over shm with an initial set of remappings.
  ShmView(
    std::shared_ptr<SharedMemory> shm,
    std::unordered_map<std::string, std::string> remappings);

  /// @brief Add or replace a remapping from a local key to a shared registry key.
  void addRemapping(const std::string & from, const std::string & to);

  /// @brief Remove a remapping if it exists.
  void removeRemapping(const std::string & from);

  /// @brief Replace all remappings for this view.
  void setRemappings(std::unordered_map<std::string, std::string> remappings);

  /// @brief Return a copy of all remappings configured for this view.
  std::unordered_map<std::string, std::string> getRemappings() const;

  /// @brief Return true if key has a local remapping in this view.
  bool hasRemapping(const std::string & key) const;

  /// @brief Return the remapped key, or key unchanged when no remapping exists.
  std::string resolveKey(const std::string & key) const;

  /// @brief Store value at the resolved key.
  template<typename T>
  void set(const std::string & key, T value)
  {
    shm_->set<T>(resolveKey(key), std::move(value));
  }

  /// @brief Store a non-null shared object at the resolved key.
  template<typename T>
  void setShared(const std::string & key, std::shared_ptr<T> value)
  {
    shm_->setShared<T>(resolveKey(key), std::move(value));
  }

  /// @brief Return or construct an object atomically at the resolved registry key.
  /// Arguments are forwarded only when construction is needed; type mismatches throw.
  template<typename T, typename ... Args>
  std::shared_ptr<T> getOrCreate(const std::string & key, Args && ... args)
  {
    return shm_->getOrCreate<T>(resolveKey(key), std::forward<Args>(args)...);
  }

  /// @brief Get a value from the resolved key.
  template<typename T>
  std::shared_ptr<T> get(const std::string & key) const
  {
    return shm_->get<T>(resolveKey(key));
  }

  /// @brief Try to get a value from the resolved key.
  template<typename T>
  std::shared_ptr<T> tryGet(const std::string & key) const
  {
    return shm_->tryGet<T>(resolveKey(key));
  }

  /// @brief Return true if any entry exists at the resolved key.
  bool contains(const std::string & key) const;

  /// @brief Return the number of entries in the underlying registry.
  std::size_t size() const;

  /// @brief Return true if the underlying registry has no entries.
  bool empty() const;

  /// @brief Return a snapshot of all underlying registry keys in unspecified order.
  std::vector<std::string> keys() const;

  /// @brief Return true if the resolved key exists and stores exactly type T.
  template<typename T>
  bool containsTyped(const std::string & key) const
  {
    return shm_->containsTyped<T>(resolveKey(key));
  }

  /// @brief Wait for availability at the key resolved when this call begins.
  bool waitFor(
    const std::string & key,
    std::chrono::nanoseconds timeout = std::chrono::nanoseconds::max()) const;

  /// @brief Register availability at the resolved key; later remapping changes do not move it.
  WaitHandle waitForAsync(const std::string & key) const;

  /// @brief Wait for the next publication at the resolved key, even if already present.
  bool waitForChange(
    const std::string & key,
    std::chrono::nanoseconds timeout = std::chrono::nanoseconds::max()) const;

  /// @brief Register a next-publication notification at the resolved key.
  WaitHandle waitForChangeAsync(const std::string & key) const;

  /// @brief Cancel the resolved key's pending request for every consumer of that key.
  bool cancelWaits(const std::string & key);

  /// @brief Cancel all pending requests in the shared registry, including other views' keys.
  std::size_t cancelAllWaits();

  /// @brief Remove the entry at the resolved key if it exists.
  void remove(const std::string & key);

private:
  std::shared_ptr<SharedMemory> shm_;
  std::unordered_map<std::string, std::string> remappings_;
  mutable std::shared_mutex remapping_mutex_;
};

}  // namespace component_shm

#endif  // COMPONENT_SHM__SHM_VIEW_HPP_
