// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <thread>

#include "component_shm_signal/signal.hpp"

namespace
{

using component_shm_signal::Signal;
using namespace std::chrono_literals;

TEST(SignalConcurrencyTest, registration_and_disconnect_work_while_callback_is_running)
{
  Signal<> signal;
  std::promise<void> entered;
  auto entry = entered.get_future();
  std::promise<void> release;
  auto released = release.get_future().share();
  auto first = signal.subscribe([&]() {
        entered.set_value();
        released.wait();
    });
  int second_calls = 0;
  auto second = signal.subscribe([&]() {++second_calls;});
  std::thread writer([&]() {signal.trigger();});

  const auto status = entry.wait_for(5s);
  second.disconnect();
  int added_calls = 0;
  auto added = signal.subscribe([&]() {++added_calls;});
  release.set_value();
  writer.join();

  EXPECT_EQ(status, std::future_status::ready);
  EXPECT_EQ(second_calls, 0);
  EXPECT_EQ(added_calls, 0);
  first.disconnect();
  signal.trigger();
  EXPECT_EQ(added_calls, 1);
}

TEST(SignalConcurrencyTest, disconnect_does_not_wait_and_in_flight_capture_stays_alive)
{
  Signal<> signal;
  std::promise<void> entered;
  auto entry = entered.get_future();
  std::promise<void> release;
  auto released = release.get_future().share();
  auto payload = std::make_shared<int>(42);
  const std::weak_ptr<int> weak = payload;
  auto subscription = signal.subscribe([&, payload]() {
        entered.set_value();
        released.wait();
        EXPECT_EQ(*payload, 42);
    });
  payload.reset();
  std::thread writer([&]() {signal.trigger();});

  const auto status = entry.wait_for(5s);
  subscription.disconnect();
  EXPECT_FALSE(subscription.connected());
  if (status == std::future_status::ready) {
    EXPECT_FALSE(weak.expired());
  }
  release.set_value();
  writer.join();

  EXPECT_EQ(status, std::future_status::ready);
  EXPECT_TRUE(weak.expired());
  EXPECT_NO_THROW(signal.trigger());
}

TEST(SignalConcurrencyTest, caller_owned_signal_stays_alive_until_trigger_finishes)
{
  auto signal = std::make_shared<Signal<>>();
  const std::weak_ptr<Signal<>> weak = signal;
  std::promise<void> entered;
  auto entry = entered.get_future();
  std::promise<void> release;
  auto released = release.get_future().share();
  auto subscription = signal->subscribe([&]() {
        entered.set_value();
        released.wait();
      });
  std::thread writer([signal]() {signal->trigger();});

  const auto status = entry.wait_for(5s);
  signal.reset();
  EXPECT_FALSE(weak.expired());
  release.set_value();
  writer.join();

  EXPECT_EQ(status, std::future_status::ready);
  EXPECT_TRUE(weak.expired());
  EXPECT_FALSE(subscription.connected());
}

TEST(SignalConcurrencyTest, concurrent_triggers_can_invoke_the_same_callback)
{
  Signal<> signal;
  std::mutex mutex;
  std::condition_variable condition;
  int entries = 0;
  std::atomic<int> rendezvous{0};
  auto subscription = signal.subscribe([&]() {
        std::unique_lock<std::mutex> lock(mutex);
        ++entries;
        condition.notify_all();
        if (condition.wait_for(lock, 5s, [&]() {return entries == 2;})) {
          ++rendezvous;
        }
    });

  std::thread first([&]() {signal.trigger();});
  std::thread second([&]() {signal.trigger();});
  first.join();
  second.join();
  EXPECT_EQ(rendezvous.load(), 2);
}

TEST(SignalConcurrencyTest, concurrent_registration_and_triggering_preserve_live_subscription)
{
  Signal<> signal;
  std::atomic<int> calls{0};
  std::atomic<int> temporary_calls{0};
  auto persistent = signal.subscribe([&]() {++calls;});
  std::promise<void> start;
  auto started = start.get_future().share();
  std::thread writer([&]() {
      started.wait();
      for (int iteration = 0; iteration < 500; ++iteration) {
        signal.trigger();
      }
    });
  std::thread registrar([&]() {
      started.wait();
      for (int iteration = 0; iteration < 500; ++iteration) {
        auto temporary = signal.subscribe([&]() {++temporary_calls;});
        temporary.disconnect();
      }
    });
  start.set_value();
  writer.join();
  registrar.join();

  EXPECT_EQ(calls.load(), 500);
  const auto before = temporary_calls.load();
  signal.trigger();
  EXPECT_EQ(calls.load(), 501);
  EXPECT_EQ(temporary_calls.load(), before);
}

}  // namespace
