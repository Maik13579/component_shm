// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include "component_shm/shared_memory.hpp"

namespace component_shm
{

std::shared_ptr<SharedMemory> SharedMemory::instance()
{
  static std::weak_ptr<SharedMemory> weak_instance;
  static std::mutex instance_mutex;

  std::lock_guard<std::mutex> lock(instance_mutex);
  auto instance = weak_instance.lock();
  if (!instance) {
    instance = std::make_shared<SharedMemory>();
    weak_instance = instance;
  }
  return instance;
}

bool SharedMemory::contains(const std::string & key) const
{
  std::shared_lock<std::shared_mutex> lock(mutex_);
  return storage_.find(key) != storage_.end();
}

std::size_t SharedMemory::size() const
{
  std::shared_lock<std::shared_mutex> lock(mutex_);
  return storage_.size();
}

bool SharedMemory::empty() const
{
  std::shared_lock<std::shared_mutex> lock(mutex_);
  return storage_.empty();
}

std::vector<std::string> SharedMemory::keys() const
{
  std::shared_lock<std::shared_mutex> lock(mutex_);
  std::vector<std::string> keys;
  keys.reserve(storage_.size());
  for (const auto & entry : storage_) {
    keys.push_back(entry.first);
  }
  return keys;
}

void SharedMemory::remove(const std::string & key)
{
  std::unique_lock<std::shared_mutex> lock(mutex_);
  storage_.erase(key);
}

void SharedMemory::clear()
{
  std::unique_lock<std::shared_mutex> lock(mutex_);
  storage_.clear();
}

}  // namespace component_shm
