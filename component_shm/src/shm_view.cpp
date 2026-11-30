// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include "component_shm/shm_view.hpp"

#include <mutex>

namespace component_shm
{

ShmView::ShmView(std::shared_ptr<SharedMemory> shm)
: shm_(std::move(shm))
{
  if (!shm_) {
    throw std::invalid_argument("component_shm::ShmView requires a SharedMemory instance");
  }
}

ShmView::ShmView(
  std::shared_ptr<SharedMemory> shm,
  std::unordered_map<std::string, std::string> remappings)
: ShmView(std::move(shm))
{
  remappings_ = std::move(remappings);
}

void ShmView::addRemapping(const std::string & from, const std::string & to)
{
  std::unique_lock<std::shared_mutex> lock(remapping_mutex_);
  remappings_[from] = to;
}

void ShmView::removeRemapping(const std::string & from)
{
  std::unique_lock<std::shared_mutex> lock(remapping_mutex_);
  remappings_.erase(from);
}

void ShmView::setRemappings(std::unordered_map<std::string, std::string> remappings)
{
  std::unique_lock<std::shared_mutex> lock(remapping_mutex_);
  remappings_ = std::move(remappings);
}

std::unordered_map<std::string, std::string> ShmView::getRemappings() const
{
  std::shared_lock<std::shared_mutex> lock(remapping_mutex_);
  return remappings_;
}

bool ShmView::hasRemapping(const std::string & key) const
{
  std::shared_lock<std::shared_mutex> lock(remapping_mutex_);
  return remappings_.find(key) != remappings_.end();
}

std::string ShmView::resolveKey(const std::string & key) const
{
  std::shared_lock<std::shared_mutex> lock(remapping_mutex_);
  const auto it = remappings_.find(key);
  if (it != remappings_.end()) {
    return it->second;
  }
  return key;
}

bool ShmView::contains(const std::string & key) const
{
  return shm_->contains(resolveKey(key));
}

std::size_t ShmView::size() const
{
  return shm_->size();
}

bool ShmView::empty() const
{
  return shm_->empty();
}

std::vector<std::string> ShmView::keys() const
{
  return shm_->keys();
}

void ShmView::remove(const std::string & key)
{
  shm_->remove(resolveKey(key));
}

bool ShmView::waitFor(const std::string & key, std::chrono::nanoseconds timeout) const
{
  return shm_->waitFor(resolveKey(key), timeout);
}

WaitHandle ShmView::waitForAsync(const std::string & key) const
{
  return shm_->waitForAsync(resolveKey(key));
}

bool ShmView::waitForChange(const std::string & key, std::chrono::nanoseconds timeout) const
{
  return shm_->waitForChange(resolveKey(key), timeout);
}

WaitHandle ShmView::waitForChangeAsync(const std::string & key) const
{
  return shm_->waitForChangeAsync(resolveKey(key));
}

bool ShmView::cancelWaits(const std::string & key)
{
  return shm_->cancelWaits(resolveKey(key));
}

std::size_t ShmView::cancelAllWaits()
{
  return shm_->cancelAllWaits();
}

}  // namespace component_shm
