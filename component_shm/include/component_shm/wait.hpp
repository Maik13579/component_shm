// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#ifndef COMPONENT_SHM__WAIT_HPP_
#define COMPONENT_SHM__WAIT_HPP_

#include <chrono>
#include <exception>
#include <future>
#include <memory>

namespace component_shm
{

/// @brief Notification-only result shared by consumers waiting for a registry key.
using WaitFuture = std::shared_future<void>;

/// @brief Immutable shared future handle; get() observes success or throws WaitCancelled.
using WaitHandle = std::shared_ptr<const WaitFuture>;

/// @brief A pending key wait was explicitly cancelled or its registry was destroyed.
class WaitCancelled final : public std::exception
{
public:
  const char * what() const noexcept override;
};

}  // namespace component_shm

#endif  // COMPONENT_SHM__WAIT_HPP_
