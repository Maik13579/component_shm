// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "component_shm/shm_view.hpp"
#include "component_shm_signal/signal.hpp"

namespace
{

using UpdateSignal = component_shm_signal::Signal<const std::string &, int>;

TEST(ShmSignalTest, remapped_views_share_signal_and_receive_explicit_triggers)
{
  auto registry = std::make_shared<component_shm::SharedMemory>();
  component_shm::ShmView producer{registry, {{"ready", "camera/ready"}}};
  component_shm::ShmView consumer{registry, {{"updates", "camera/ready"}}};
  auto signal = std::make_shared<UpdateSignal>();
  producer.setShared("ready", signal);
  auto received = consumer.get<UpdateSignal>("updates");
  ASSERT_EQ(received, signal);

  int calls = 0;
  auto subscription = received->subscribe([&](const std::string & key, int generation) {
        EXPECT_EQ(key, "frame");
        EXPECT_EQ(generation, 42);
        EXPECT_EQ(*consumer.get<int>(key), generation);
        ++calls;
    });

  producer.set<int>("frame", 42);
  EXPECT_EQ(calls, 0);
  producer.get<UpdateSignal>("ready")->trigger("frame", 42);
  EXPECT_EQ(calls, 1);
  registry->remove("camera/ready");
  received->trigger("frame", 42);
  EXPECT_EQ(calls, 2);
}

TEST(ShmSignalTest, replacement_signal_has_independent_subscriptions)
{
  component_shm::ShmView view{std::make_shared<component_shm::SharedMemory>()};
  auto original = std::make_shared<UpdateSignal>();
  view.setShared("updates", original);
  int calls = 0;
  auto subscription = view.get<UpdateSignal>("updates")->subscribe(
    [&](const std::string &, int) {++calls;});

  view.setShared("updates", std::make_shared<UpdateSignal>());
  view.get<UpdateSignal>("updates")->trigger("frame", 1);
  EXPECT_EQ(calls, 0);
  original->trigger("frame", 2);
  EXPECT_EQ(calls, 1);
}

TEST(ShmSignalTest, both_startup_orders_reuse_the_same_signal_and_preserve_subscriptions)
{
  for (bool consumer_first : {false, true}) {
    auto registry = std::make_shared<component_shm::SharedMemory>();
    component_shm::ShmView producer{registry, {{"ready", "camera/ready"}}};
    component_shm::ShmView consumer{registry, {{"updates", "camera/ready"}}};
    auto first = consumer_first ? consumer.getOrCreate<UpdateSignal>("updates") :
      producer.getOrCreate<UpdateSignal>("ready");
    int calls = 0;
    auto received = consumer.getOrCreate<UpdateSignal>("updates");
    auto subscription = received->subscribe([&](const std::string & key, int generation) {
          EXPECT_EQ(key, "frame");
          EXPECT_EQ(generation, 42);
          ++calls;
        });

    auto sender = producer.getOrCreate<UpdateSignal>("ready");
    EXPECT_EQ(first, received);
    EXPECT_EQ(sender, received);
    sender->trigger("frame", 42);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(registry->size(), 1U);
  }
}

}  // namespace
