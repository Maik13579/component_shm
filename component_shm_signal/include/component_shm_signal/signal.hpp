// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#ifndef COMPONENT_SHM_SIGNAL__SIGNAL_HPP_
#define COMPONENT_SHM_SIGNAL__SIGNAL_HPP_

#include <atomic>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace component_shm_signal
{

/// @brief Synchronous, typed callback fan-out with scoped subscriptions.
/// @tparam Args Copyable values or borrowed lvalue references passed to each callback.
/// Concurrent triggers may invoke the same callback concurrently. Callbacks run
/// without internal locks and must synchronize their own shared state.
template<typename ... Args>
class Signal
{
  static_assert(
    ((!std::is_rvalue_reference<Args>::value &&
    (std::is_lvalue_reference<Args>::value || std::is_copy_constructible<Args>::value)) && ...),
    "Signal arguments must be copyable values or lvalue references");

public:
  using Callback = std::function<void (Args...)>;

private:
  struct Slot
  {
    explicit Slot(Callback value)
    : callback(std::move(value)) {}

    Callback callback;
    std::atomic<bool> connected{true};
  };

  using Slots = std::vector<std::weak_ptr<Slot>>;

  struct State
  {
    std::mutex mutex;
    std::shared_ptr<const Slots> slots{std::make_shared<const Slots>()};
  };

public:
  /// @brief Owns one registration; destruction disconnects without waiting.
  /// Distinct handles can be used concurrently. Operations on the same handle
  /// require external synchronization. An invocation that has already checked
  /// its connected flag may finish after disconnect() returns.
  class Subscription
  {
public:
    Subscription() noexcept = default;
    Subscription(const Subscription &) = delete;
    Subscription & operator=(const Subscription &) = delete;

    Subscription(Subscription && other) noexcept
    : owner_(std::move(other.owner_)), slot_(std::move(other.slot_)) {}

    Subscription & operator=(Subscription && other) noexcept
    {
      if (this != &other) {
        disconnect();
        owner_ = std::move(other.owner_);
        slot_ = std::move(other.slot_);
      }
      return *this;
    }

    ~Subscription()
    {
      disconnect();
    }

    /// @brief Disable future dispatch; an in-flight invocation may still finish.
    void disconnect() noexcept
    {
      if (slot_) {
        slot_->connected.store(false, std::memory_order_release);
        slot_.reset();
      }
      owner_.reset();
    }

    /// @brief Whether this handle is connected to a signal that still exists.
    bool connected() const noexcept
    {
      return slot_ && !owner_.expired() &&
             slot_->connected.load(std::memory_order_acquire);
    }

private:
    friend class Signal;

    Subscription(const std::shared_ptr<State> & owner, std::shared_ptr<Slot> slot) noexcept
    : owner_(owner), slot_(std::move(slot)) {}

    std::weak_ptr<State> owner_;
    std::shared_ptr<Slot> slot_;
  };

  Signal() = default;
  Signal(const Signal &) = delete;
  Signal & operator=(const Signal &) = delete;
  Signal(Signal &&) = delete;
  Signal & operator=(Signal &&) = delete;

  /// @brief Register a callback; keep the returned handle alive to receive triggers.
  /// Registration affects subsequent snapshots. Empty callbacks are rejected.
  [[nodiscard]] Subscription subscribe(Callback callback)
  {
    if (!callback) {
      throw std::invalid_argument("component_shm_signal callback must not be empty");
    }
    auto slot = std::make_shared<Slot>(std::move(callback));
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      auto next = std::make_shared<Slots>();
      next->reserve(state_->slots->size() + 1U);
      for (const auto & previous : *state_->slots) {
        // Inspect weak ownership without destroying user captures under the lock.
        if (!previous.expired()) {
          next->push_back(previous);
        }
      }
      next->push_back(slot);
      state_->slots = std::move(next);
    }
    return Subscription{state_, std::move(slot)};
  }

  /// @brief Invoke connected callbacks in registration order on the calling thread.
  /// All eligible callbacks run, then the first exception (if any) is rethrown.
  /// References are borrowed for this call. Each value argument is copied for
  /// each callback; never move from the common arguments during fan-out.
  void trigger(Args... args) const
  {
    std::shared_ptr<const Slots> snapshot;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      snapshot = state_->slots;
    }

    std::exception_ptr first_exception;
    for (const auto & entry : *snapshot) {
      const auto slot = entry.lock();
      if (!slot || !slot->connected.load(std::memory_order_acquire)) {
        continue;
      }
      try {
        slot->callback(args ...);
      } catch (...) {
        if (!first_exception) {
          first_exception = std::current_exception();
        }
      }
    }
    if (first_exception) {
      std::rethrow_exception(first_exception);
    }
  }

private:
  std::shared_ptr<State> state_{std::make_shared<State>()};
};

}  // namespace component_shm_signal

#endif  // COMPONENT_SHM_SIGNAL__SIGNAL_HPP_
