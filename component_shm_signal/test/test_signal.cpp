// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "component_shm_signal/signal.hpp"

namespace
{

using component_shm_signal::Signal;

static_assert(!std::is_copy_constructible_v<Signal<>>);
static_assert(!std::is_move_constructible_v<Signal<>>);
static_assert(!std::is_copy_constructible_v<Signal<>::Subscription>);
static_assert(std::is_nothrow_move_constructible_v<Signal<>::Subscription>);
static_assert(std::is_nothrow_move_assignable_v<Signal<>::Subscription>);

TEST(SignalTest, empty_signal_can_be_triggered)
{
  const Signal<> signal;
  EXPECT_NO_THROW(signal.trigger());
}

TEST(SignalTest, callbacks_run_in_order_on_calling_thread)
{
  Signal<> signal;
  std::vector<int> calls;
  const auto caller = std::this_thread::get_id();
  auto first = signal.subscribe([&]() {
        EXPECT_EQ(std::this_thread::get_id(), caller);
        calls.push_back(1);
    });
  auto second = signal.subscribe([&]() {calls.push_back(2);});

  signal.trigger();
  signal.trigger();
  EXPECT_EQ(calls, (std::vector<int>{1, 2, 1, 2}));
}

TEST(SignalTest, each_callback_receives_its_own_value_copy)
{
  Signal<std::string> signal;
  std::vector<std::string> calls;
  auto first = signal.subscribe([&](std::string value) {calls.push_back(std::move(value));});
  auto second = signal.subscribe([&](std::string value) {calls.push_back(std::move(value));});

  signal.trigger("payload");
  EXPECT_EQ(calls, (std::vector<std::string>{"payload", "payload"}));
}

TEST(SignalTest, references_and_multiple_arguments_are_preserved)
{
  Signal<const std::string &, int &> signal;
  const std::string key = "input";
  int generation = 3;
  auto first = signal.subscribe([&](const std::string & received, int & value) {
        EXPECT_EQ(&received, &key);
        EXPECT_EQ(&value, &generation);
        ++value;
    });
  auto second = signal.subscribe([&](const std::string &, int & value) {EXPECT_EQ(value, 4);});

  signal.trigger(key, generation);
  EXPECT_EQ(generation, 4);
}

TEST(SignalTest, move_only_objects_can_be_borrowed)
{
  Signal<const std::unique_ptr<int> &> signal;
  const auto value = std::make_unique<int>(42);
  auto subscription = signal.subscribe([&](const std::unique_ptr<int> & received) {
        EXPECT_EQ(&received, &value);
        EXPECT_EQ(*received, 42);
    });
  signal.trigger(value);
}

TEST(SignalTest, shared_pointer_arguments_preserve_object_identity)
{
  Signal<std::shared_ptr<const int>> signal;
  const auto value = std::make_shared<const int>(42);
  std::vector<std::shared_ptr<const int>> received;
  auto first = signal.subscribe([&](auto pointer) {received.push_back(std::move(pointer));});
  auto second = signal.subscribe([&](auto pointer) {received.push_back(std::move(pointer));});

  signal.trigger(value);
  ASSERT_EQ(received.size(), 2U);
  EXPECT_EQ(received[0], value);
  EXPECT_EQ(received[1], value);
}

TEST(SignalTest, empty_callback_is_rejected)
{
  Signal<> signal;
  EXPECT_THROW((void)signal.subscribe({}), std::invalid_argument);
  EXPECT_THROW((void)signal.subscribe(nullptr), std::invalid_argument);
}

TEST(SignalTest, all_callbacks_run_before_first_exception_is_rethrown)
{
  Signal<> signal;
  std::vector<int> calls;
  auto first = signal.subscribe([&]() {calls.push_back(1);});
  auto second = signal.subscribe([]() {throw std::runtime_error("first failure");});
  auto third = signal.subscribe([]() {throw 42;});
  auto fourth = signal.subscribe([&]() {calls.push_back(4);});

  try {
    signal.trigger();
    FAIL() << "Expected the first callback exception";
  } catch (const std::runtime_error & error) {
    EXPECT_STREQ(error.what(), "first failure");
  }
  EXPECT_EQ(calls, (std::vector<int>{1, 4}));

  second.disconnect();
  EXPECT_THROW(signal.trigger(), int);
  EXPECT_EQ(calls, (std::vector<int>{1, 4, 1, 4}));
}

struct CopyProbe
{
  explicit CopyProbe(int & count)
  : copies(count) {}

  CopyProbe(const CopyProbe & other)
  : copies(other.copies) {++copies;}

  void operator()() const {}

  int & copies;
};

TEST(SignalTest, triggering_does_not_copy_callback_objects)
{
  Signal<> signal;
  int copies = 0;
  auto subscription = signal.subscribe(CopyProbe{copies});
  const int before = copies;
  for (int iteration = 0; iteration < 10; ++iteration) {
    signal.trigger();
  }
  EXPECT_EQ(copies, before);
}

}  // namespace
