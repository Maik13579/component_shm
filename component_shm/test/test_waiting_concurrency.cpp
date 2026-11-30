// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "component_shm/shared_memory.hpp"

namespace
{
using namespace std::chrono_literals;
using component_shm::WaitCancelled;
using component_shm::WaitHandle;

/// Release workers together, including on failure to reach the bounded barrier.
class StartGate
{
public:
  explicit StartGate(std::size_t expected) : expected_(expected) {}
  void arriveAndWait()
  {
    std::unique_lock<std::mutex> lock(mutex_);
    ++arrived_;
    condition_.notify_all();
    condition_.wait(lock, [&]() {return released_;});
  }
  bool releaseWhenReady()
  {
    std::unique_lock<std::mutex> lock(mutex_);
    const bool ready = condition_.wait_for(lock, 5s, [&]() {return arrived_ == expected_;});
    released_ = true;
    condition_.notify_all();
    return ready;
  }
private:
  std::size_t expected_;
  std::size_t arrived_{0};
  bool released_{false};
  std::mutex mutex_;
  std::condition_variable condition_;
};

TEST(WaitingConcurrencyTest, one_publication_wakes_all_consumers_of_one_shared_request)
{
  component_shm::SharedMemory registry;
  constexpr std::size_t count = 16;
  StartGate registered(count);
  std::vector<WaitHandle> handles(count);
  std::vector<int> completed(count, 0);
  std::vector<std::thread> workers;
  for (std::size_t i = 0; i < count; ++i) {
    workers.emplace_back([&, i]() {
      handles[i] = registry.waitForAsync("value");
      registered.arriveAndWait();
      const auto future = *handles[i];
      if (future.wait_for(5s) == std::future_status::ready) {
        future.get();
        completed[i] = 1;
      }
    });
  }
  const bool all_registered = registered.releaseWhenReady();
  registry.set<int>("value", 42);
  for (auto & worker : workers) {
    worker.join();
  }
  ASSERT_TRUE(all_registered);
  for (std::size_t i = 0; i < count; ++i) {
    EXPECT_EQ(completed[i], 1);
    EXPECT_EQ(handles[i], handles.front());
  }
  EXPECT_EQ(registry.cancelAllWaits(), 0U);
}

TEST(WaitingConcurrencyTest, publication_racing_registration_never_loses_a_notification)
{
  component_shm::SharedMemory registry;
  constexpr std::size_t count = 1000;
  StartGate start(2);
  std::vector<WaitHandle> handles(count);
  std::thread consumer([&]() {
    start.arriveAndWait();
    for (std::size_t i = 0; i < count; ++i) {
      handles[i] = registry.waitForAsync(std::to_string(i));
      if (i % 16 == 0) {std::this_thread::yield();}
    }
  });
  std::thread producer([&]() {
    start.arriveAndWait();
    for (std::size_t i = 0; i < count; ++i) {
      registry.set<int>(std::to_string(i), static_cast<int>(i));
      if (i % 16 == 0) {std::this_thread::yield();}
    }
  });
  const bool started = start.releaseWhenReady();
  consumer.join();
  producer.join();
  ASSERT_TRUE(started);
  for (const auto & handle : handles) {
    ASSERT_EQ(handle->wait_for(0ns), std::future_status::ready);
    EXPECT_NO_THROW(handle->get());
  }
  EXPECT_EQ(registry.cancelAllWaits(), 0U);
}

TEST(WaitingConcurrencyTest, racing_publication_and_cancellation_settle_each_generation_once)
{
  component_shm::SharedMemory registry;
  for (int i = 0; i < 200; ++i) {
    const auto key = std::to_string(i);
    auto handle = registry.waitForChangeAsync(key);
    StartGate start(2);
    bool cancelled = false;
    std::exception_ptr producer_error;
    std::thread producer([&]() {
      start.arriveAndWait();
      try {registry.set<int>(key, i);} catch (...) {producer_error = std::current_exception();}
    });
    std::thread canceller([&]() {
      start.arriveAndWait();
      cancelled = registry.cancelWaits(key);
    });
    const bool started = start.releaseWhenReady();
    producer.join();
    canceller.join();
    ASSERT_TRUE(started);
    EXPECT_FALSE(producer_error);
    ASSERT_EQ(handle->wait_for(0ns), std::future_status::ready);
    if (cancelled) {
      EXPECT_THROW(handle->get(), WaitCancelled);
    } else {
      EXPECT_NO_THROW(handle->get());
    }
    auto next = registry.waitForChangeAsync(key);
    EXPECT_NE(handle, next);
    registry.set<int>(key, i);
    ASSERT_EQ(next->wait_for(0ns), std::future_status::ready);
    EXPECT_NO_THROW(next->get());
  }
}

TEST(WaitingConcurrencyTest, concurrent_cancel_all_registration_and_writes_leave_terminal_futures)
{
  component_shm::SharedMemory registry;
  constexpr std::size_t count = 500;
  StartGate start(3);
  std::vector<WaitHandle> handles(count);
  std::thread consumer([&]() {
    start.arriveAndWait();
    for (std::size_t i = 0; i < count; ++i) {
      handles[i] = registry.waitForChangeAsync(std::to_string(i));
    }
  });
  std::thread producer([&]() {
    start.arriveAndWait();
    for (std::size_t i = 0; i < count; ++i) {
      registry.set<int>(std::to_string(i), 42);
    }
  });
  std::thread canceller([&]() {
    start.arriveAndWait();
    for (std::size_t i = 0; i < count; ++i) {
      registry.cancelAllWaits();
    }
  });
  const bool started = start.releaseWhenReady();
  consumer.join();
  producer.join();
  canceller.join();
  registry.cancelAllWaits();
  ASSERT_TRUE(started);
  for (const auto & handle : handles) {
    ASSERT_EQ(handle->wait_for(0ns), std::future_status::ready);
    try {handle->get();} catch (const WaitCancelled &) {}
  }
}

/// Keep acting across the registration race until the consumer reports completion.
template<typename Action>
bool driveUntilReady(std::future<bool> & result, Action action)
{
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (result.wait_for(0ns) != std::future_status::ready &&
    std::chrono::steady_clock::now() < deadline)
  {
    action();
    result.wait_for(1ms);
  }
  return result.wait_for(0ns) == std::future_status::ready;
}

TEST(WaitingConcurrencyTest, blocking_wrappers_return_true_on_publication)
{
  for (bool change : {false, true}) {
    component_shm::SharedMemory registry;
    if (change) {registry.set<int>("value", 0);}
    auto result = std::async(std::launch::async, [&]() {
      return change ? registry.waitForChange("value", 5s) : registry.waitFor("value", 5s);
    });
    const bool completed = driveUntilReady(result, [&]() {registry.set<int>("value", 42);});
    EXPECT_TRUE(result.get());  // The tested wait is bounded even if registration failed.
    EXPECT_TRUE(completed);
  }
}

TEST(WaitingConcurrencyTest, blocking_wrappers_return_false_on_explicit_cancellation)
{
  for (bool change : {false, true}) {
    component_shm::SharedMemory registry;
    if (change) {registry.set<int>("value", 0);}
    auto result = std::async(std::launch::async, [&]() {
      return change ? registry.waitForChange("value", 5s) : registry.waitFor("value", 5s);
    });
    const bool completed = driveUntilReady(result, [&]() {registry.cancelWaits("value");});
    EXPECT_FALSE(result.get());
    EXPECT_TRUE(completed);  // Finishes before its timeout, through cancellation.
  }
}

}  // namespace
