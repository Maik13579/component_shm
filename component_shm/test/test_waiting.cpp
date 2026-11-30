// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>

#include "component_shm/shm_view.hpp"

namespace
{
using namespace std::chrono_literals;
using component_shm::WaitCancelled;
using component_shm::WaitHandle;

class WaitingTest : public ::testing::Test
{
protected:
  component_shm::SharedMemory registry;
};

TEST_F(WaitingTest, existing_keys_are_ready_without_type_checks_or_payload_results)
{
  registry.set<int>("value", 42);
  const auto & readonly = registry;
  auto handle = readonly.waitForAsync("value");
  ASSERT_NE(handle, nullptr);
  EXPECT_EQ(handle->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(handle->get());
  EXPECT_NO_THROW(handle->get());  // Shared futures remain usable after get().
  EXPECT_TRUE(readonly.waitFor("value"));
  EXPECT_TRUE(readonly.waitFor("value", 0ns));
  EXPECT_TRUE(readonly.waitFor("value", -1ns));
  EXPECT_THROW(registry.get<std::string>("value"), std::bad_cast);
  EXPECT_EQ(registry.cancelAllWaits(), 0U);
}

TEST_F(WaitingTest, missing_keys_share_one_request_across_both_modes)
{
  auto available = registry.waitForAsync("value");
  auto same = registry.waitForAsync("value");
  auto next_write = registry.waitForChangeAsync("value");
  EXPECT_EQ(available, same);
  EXPECT_EQ(available, next_write);
  EXPECT_EQ(available->wait_for(0ns), std::future_status::timeout);
  EXPECT_TRUE(registry.empty());
  EXPECT_TRUE(registry.keys().empty());
  EXPECT_FALSE(registry.contains("value"));

  registry.set<int>("other", 1);
  EXPECT_EQ(available->wait_for(0ns), std::future_status::timeout);
  registry.set<int>("value", 42);
  ASSERT_EQ(available->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(available->get());
  EXPECT_NO_THROW(next_write->get());
  EXPECT_EQ(registry.cancelAllWaits(), 0U);
}

TEST_F(WaitingTest, availability_does_not_join_a_change_wait_for_an_existing_key)
{
  registry.set<int>("value", 42);
  auto changed = registry.waitForChangeAsync("value");
  auto available = registry.waitForAsync("value");
  EXPECT_NE(changed, available);
  EXPECT_TRUE(registry.waitFor("value", 0ns));
  EXPECT_EQ(changed->wait_for(0ns), std::future_status::timeout);
  EXPECT_FALSE(registry.waitForChange("value", 0ns));
  EXPECT_EQ(changed, registry.waitForChangeAsync("value"));

  registry.set<int>("value", 42);  // An identical publication still counts.
  ASSERT_EQ(changed->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(changed->get());
  auto later = registry.waitForChangeAsync("value");
  EXPECT_NE(changed, later);
  EXPECT_EQ(later->wait_for(0ns), std::future_status::timeout);
  registry.set<int>("value", 43);
  ASSERT_EQ(later->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(later->get());
}

TEST_F(WaitingTest, timeouts_leave_the_shared_request_available_for_later_publication)
{
  auto pending = registry.waitForAsync("missing");
  EXPECT_FALSE(registry.waitFor("missing", 0ns));
  EXPECT_FALSE(registry.waitFor("missing", -1ns));
  EXPECT_FALSE(registry.waitFor("missing", 1ms));
  EXPECT_FALSE(registry.waitForChange("missing", 1ms));
  EXPECT_EQ(pending, registry.waitForAsync("missing"));
  EXPECT_EQ(pending->wait_for(0ns), std::future_status::timeout);

  registry.set<int>("missing", 1);
  ASSERT_EQ(pending->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(pending->get());
}

TEST_F(WaitingTest, shared_publications_notify_even_when_the_pointer_is_unchanged)
{
  auto value = std::make_shared<int>(42);
  auto first = registry.waitForAsync("value");
  registry.setShared("value", value);
  ASSERT_EQ(first->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(first->get());

  auto changed = registry.waitForChangeAsync("value");
  registry.setShared("value", value);
  ASSERT_EQ(changed->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(changed->get());
  EXPECT_EQ(registry.get<int>("value"), value);
}

TEST_F(WaitingTest, get_or_create_notifies_only_on_insertion)
{
  auto first = registry.waitForAsync("mutex");
  auto value = registry.getOrCreate<std::mutex>("mutex");
  ASSERT_EQ(first->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(first->get());

  auto changed = registry.waitForChangeAsync("mutex");
  EXPECT_EQ(registry.getOrCreate<std::mutex>("mutex"), value);
  EXPECT_EQ(changed->wait_for(0ns), std::future_status::timeout);
}

TEST_F(WaitingTest, failed_publications_leave_requests_pending)
{
  struct Throwing
  {
    Throwing() {throw std::runtime_error("construction failed");}
  };
  struct ThrowOnMove
  {
    ThrowOnMove() = default;
    ThrowOnMove(const ThrowOnMove &) = default;
    ThrowOnMove(ThrowOnMove &&) {throw std::runtime_error("move failed");}
  };

  auto pending = registry.waitForAsync("value");
  EXPECT_THROW(registry.getOrCreate<Throwing>("value"), std::runtime_error);
  EXPECT_THROW(registry.setShared<int>("value", nullptr), std::invalid_argument);
  ThrowOnMove value;
  EXPECT_THROW(registry.set("value", value), std::runtime_error);
  EXPECT_EQ(pending, registry.waitForAsync("value"));
  EXPECT_EQ(pending->wait_for(0ns), std::future_status::timeout);

  registry.set<int>("value", 42);
  auto changed = registry.waitForChangeAsync("value");
  EXPECT_THROW(registry.getOrCreate<std::string>("value", "wrong"), std::bad_cast);
  EXPECT_EQ(changed->wait_for(0ns), std::future_status::timeout);
  registry.set<int>("value", 43);
  EXPECT_EQ(changed->wait_for(0ns), std::future_status::ready);
}

TEST_F(WaitingTest, removal_and_clear_leave_both_wait_modes_pending)
{
  registry.set<int>("value", 42);
  auto changed = registry.waitForChangeAsync("value");
  registry.remove("value");
  EXPECT_EQ(changed->wait_for(0ns), std::future_status::timeout);
  EXPECT_EQ(changed, registry.waitForAsync("value"));

  registry.set<int>("other", 1);
  registry.clear();
  EXPECT_EQ(changed->wait_for(0ns), std::future_status::timeout);
  registry.set<int>("value", 43);
  ASSERT_EQ(changed->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(changed->get());
}

TEST_F(WaitingTest, notifications_do_not_reserve_or_retain_stored_data)
{
  auto available = registry.waitForAsync("value");
  auto value = std::make_shared<int>(42);
  std::weak_ptr<int> weak = value;
  registry.setShared("value", value);
  value.reset();
  registry.remove("value");

  EXPECT_TRUE(weak.expired());
  ASSERT_EQ(available->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(available->get());
  EXPECT_THROW(registry.get<int>("value"), std::out_of_range);
}

TEST_F(WaitingTest, cancellation_affects_one_shared_request_and_allows_a_new_generation)
{
  auto first = registry.waitForAsync("value");
  auto second = registry.waitForChangeAsync("value");
  auto other = registry.waitForAsync("other");
  ASSERT_TRUE(registry.cancelWaits("value"));
  EXPECT_FALSE(registry.cancelWaits("value"));
  ASSERT_EQ(first->wait_for(0ns), std::future_status::ready);
  EXPECT_THROW(first->get(), WaitCancelled);
  EXPECT_THROW(second->get(), WaitCancelled);
  EXPECT_EQ(other->wait_for(0ns), std::future_status::timeout);

  auto replacement = registry.waitForAsync("value");
  EXPECT_NE(first, replacement);
  registry.set<int>("value", 42);
  ASSERT_EQ(replacement->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(replacement->get());
  EXPECT_THROW(first->get(), WaitCancelled);
  EXPECT_TRUE(registry.contains("value"));
}

TEST_F(WaitingTest, cancelling_all_waits_counts_keys_and_preserves_stored_values)
{
  registry.set<int>("present", 42);
  auto first = registry.waitForAsync("missing");
  auto same = registry.waitForChangeAsync("missing");
  auto present = registry.waitForChangeAsync("present");
  EXPECT_EQ(registry.cancelAllWaits(), 2U);
  EXPECT_EQ(registry.cancelAllWaits(), 0U);
  ASSERT_EQ(first->wait_for(0ns), std::future_status::ready);
  ASSERT_EQ(present->wait_for(0ns), std::future_status::ready);
  EXPECT_THROW(first->get(), WaitCancelled);
  EXPECT_THROW(same->get(), WaitCancelled);
  EXPECT_THROW(present->get(), WaitCancelled);
  EXPECT_EQ(*registry.get<int>("present"), 42);
  EXPECT_TRUE(registry.waitFor("present", 0ns));
}

TEST(WaitingLifetimeTest, destroying_the_registry_cancels_futures_without_an_ownership_cycle)
{
  WaitHandle available, changed;
  std::weak_ptr<component_shm::SharedMemory> weak;
  {
    auto owner = std::make_shared<component_shm::SharedMemory>();
    weak = owner;
    available = owner->waitForAsync("missing");
    changed = owner->waitForChangeAsync("another");
  }
  EXPECT_TRUE(weak.expired());
  ASSERT_EQ(available->wait_for(0ns), std::future_status::ready);
  ASSERT_EQ(changed->wait_for(0ns), std::future_status::ready);
  EXPECT_THROW(available->get(), WaitCancelled);
  EXPECT_THROW(changed->get(), WaitCancelled);
}

TEST_F(WaitingTest, remapped_waits_share_resolved_keys_and_remain_bound_after_remapping)
{
  auto owner = std::make_shared<component_shm::SharedMemory>();
  component_shm::ShmView producer{owner, {{"output", "shared"}}};
  component_shm::ShmView consumer{owner, {{"input", "shared"}}};
  const auto & readonly = consumer;
  auto first = readonly.waitForAsync("input");
  EXPECT_EQ(first, producer.waitForChangeAsync("output"));
  EXPECT_FALSE(readonly.waitFor("input", 0ns));
  consumer.addRemapping("input", "different");
  owner->set<int>("different", 1);
  EXPECT_EQ(first->wait_for(0ns), std::future_status::timeout);
  producer.set<int>("output", 42);
  ASSERT_EQ(first->wait_for(0ns), std::future_status::ready);
  EXPECT_NO_THROW(first->get());

  auto changed = producer.waitForChangeAsync("output");
  EXPECT_FALSE(producer.waitForChange("output", 0ns));
  EXPECT_TRUE(producer.cancelWaits("output"));
  EXPECT_THROW(changed->get(), WaitCancelled);
}

TEST_F(WaitingTest, view_cancellation_of_all_waits_is_registry_wide)
{
  auto owner = std::make_shared<component_shm::SharedMemory>();
  component_shm::ShmView first{owner, {{"local", "global"}}};
  component_shm::ShmView second{owner};
  auto a = first.waitForAsync("local");
  auto b = second.waitForChangeAsync("other");
  EXPECT_EQ(first.cancelAllWaits(), 2U);
  EXPECT_THROW(a->get(), WaitCancelled);
  EXPECT_THROW(b->get(), WaitCancelled);
  EXPECT_FALSE(first.cancelWaits("local"));
  EXPECT_FALSE(owner->contains("local"));
  EXPECT_FALSE(owner->contains("global"));
}

}  // namespace
