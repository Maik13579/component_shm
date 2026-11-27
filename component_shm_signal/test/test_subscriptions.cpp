// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <memory>
#include <utility>
#include <vector>

#include "component_shm_signal/signal.hpp"

namespace
{

using component_shm_signal::Signal;

TEST(SubscriptionTest, default_and_scoped_handles_disconnect_safely)
{
  Signal<>::Subscription empty;
  EXPECT_FALSE(empty.connected());
  empty.disconnect();

  Signal<> signal;
  int calls = 0;
  {
    auto subscription = signal.subscribe([&]() {++calls;});
    EXPECT_TRUE(subscription.connected());
    signal.trigger();
  }
  signal.trigger();
  EXPECT_EQ(calls, 1);
}

TEST(SubscriptionTest, explicit_disconnect_is_idempotent_and_releases_captures)
{
  Signal<> signal;
  auto payload = std::make_shared<int>(42);
  const std::weak_ptr<int> weak = payload;
  auto subscription = signal.subscribe([payload]() {});
  payload.reset();
  EXPECT_FALSE(weak.expired());

  subscription.disconnect();
  EXPECT_FALSE(subscription.connected());
  EXPECT_TRUE(weak.expired());
  subscription.disconnect();
  EXPECT_NO_THROW(signal.trigger());
}

TEST(SubscriptionTest, move_construction_transfers_registration)
{
  Signal<> signal;
  int calls = 0;
  auto original = signal.subscribe([&]() {++calls;});
  auto moved = std::move(original);
  EXPECT_FALSE(original.connected());
  EXPECT_TRUE(moved.connected());
  signal.trigger();
  EXPECT_EQ(calls, 1);
}

TEST(SubscriptionTest, move_assignment_disconnects_previous_registration)
{
  Signal<> first_signal;
  Signal<> second_signal;
  int first_calls = 0;
  int second_calls = 0;
  auto first = first_signal.subscribe([&]() {++first_calls;});
  auto second = second_signal.subscribe([&]() {++second_calls;});
  second = std::move(first);

  EXPECT_FALSE(first.connected());
  EXPECT_TRUE(second.connected());
  first_signal.trigger();
  second_signal.trigger();
  EXPECT_EQ(first_calls, 1);
  EXPECT_EQ(second_calls, 0);
}

TEST(SubscriptionTest, handle_can_outlive_signal)
{
  Signal<>::Subscription subscription;
  {
    Signal<> signal;
    subscription = signal.subscribe([]() {});
    EXPECT_TRUE(subscription.connected());
  }
  EXPECT_FALSE(subscription.connected());
  subscription.disconnect();
}

TEST(SubscriptionTest, disconnecting_a_later_callback_skips_it_in_current_trigger)
{
  Signal<> signal;
  std::vector<int> calls;
  Signal<>::Subscription second;
  auto first = signal.subscribe([&]() {
        calls.push_back(1);
        second.disconnect();
    });
  second = signal.subscribe([&]() {calls.push_back(2);});
  auto third = signal.subscribe([&]() {calls.push_back(3);});

  signal.trigger();
  EXPECT_EQ(calls, (std::vector<int>{1, 3}));
}

TEST(SubscriptionTest, callbacks_can_disconnect_themselves)
{
  Signal<> signal;
  int calls = 0;
  Signal<>::Subscription subscription;
  subscription = signal.subscribe([&]() {
        subscription.disconnect();
        ++calls;
    });
  signal.trigger();
  signal.trigger();
  EXPECT_EQ(calls, 1);
}

TEST(SubscriptionTest, callbacks_registered_during_dispatch_wait_for_next_snapshot)
{
  Signal<> signal;
  Signal<>::Subscription added;
  std::vector<int> calls;
  auto first = signal.subscribe([&]() {
        calls.push_back(1);
        if (!added.connected()) {
          added = signal.subscribe([&]() {calls.push_back(2);});
        }
    });

  signal.trigger();
  EXPECT_EQ(calls, (std::vector<int>{1}));
  signal.trigger();
  EXPECT_EQ(calls, (std::vector<int>{1, 1, 2}));
}

TEST(SubscriptionTest, recursive_trigger_has_its_own_snapshot)
{
  Signal<int> signal;
  std::vector<int> calls;
  auto first = signal.subscribe([&](int depth) {
        calls.push_back(depth);
        if (depth == 0) {
          signal.trigger(1);
        }
    });
  auto second = signal.subscribe([&](int depth) {calls.push_back(depth + 10);});

  signal.trigger(0);
  EXPECT_EQ(calls, (std::vector<int>{0, 1, 11, 10}));
}

TEST(SubscriptionTest, new_registrations_preserve_order_after_expired_entries)
{
  Signal<> signal;
  std::vector<int> calls;
  auto first = signal.subscribe([&]() {calls.push_back(1);});
  auto second = signal.subscribe([&]() {calls.push_back(2);});
  first.disconnect();
  auto third = signal.subscribe([&]() {calls.push_back(3);});

  signal.trigger();
  EXPECT_EQ(calls, (std::vector<int>{2, 3}));
}

}  // namespace
