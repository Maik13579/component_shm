// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "component_shm/shm_view.hpp"

namespace
{

struct NonMovable
{
  NonMovable(std::string label, std::unique_ptr<int> payload, std::atomic<int> & constructions)
  : label(std::move(label)), payload(std::move(payload))
  {
    ++constructions;
  }

  NonMovable(const NonMovable &) = delete;
  NonMovable & operator=(const NonMovable &) = delete;
  NonMovable(NonMovable &&) = delete;
  NonMovable & operator=(NonMovable &&) = delete;

  std::string label;
  std::unique_ptr<int> payload;
};

struct ThrowOnRequest
{
  ThrowOnRequest(bool fail, int & constructions)
  {
    ++constructions;
    if (fail) {
      throw std::runtime_error("construction failed");
    }
  }
};

class GetOrCreateTest : public ::testing::Test
{
protected:
  std::shared_ptr<component_shm::SharedMemory> registry_{
    std::make_shared<component_shm::SharedMemory>()};
};

TEST_F(GetOrCreateTest, constructs_nonmovable_value_and_preserves_unused_arguments)
{
  std::atomic<int> constructions{0};
  std::string label = "original";
  auto payload = std::make_unique<int>(42);
  auto * address = payload.get();
  auto first = registry_->getOrCreate<NonMovable>(
    "object", label, std::move(payload), constructions);

  EXPECT_EQ(payload, nullptr);
  EXPECT_EQ(label, "original");
  EXPECT_EQ(first->label, label);
  EXPECT_EQ(first->payload.get(), address);
  EXPECT_EQ(*first->payload, 42);

  auto unused = std::make_unique<int>(99);
  auto second = registry_->getOrCreate<NonMovable>(
    "object", "ignored", std::move(unused), constructions);

  EXPECT_EQ(first, second);
  ASSERT_NE(unused, nullptr);
  EXPECT_EQ(*unused, 99);
  EXPECT_EQ(constructions.load(), 1);
  EXPECT_EQ(registry_->get<NonMovable>("object"), first);
  EXPECT_EQ(registry_->size(), 1U);
}

TEST_F(GetOrCreateTest, supports_default_construction_and_cv_qualified_access)
{
  auto value = registry_->getOrCreate<int>("value");
  auto readonly = registry_->getOrCreate<const int>("value", 42);
  static_assert(std::is_same_v<decltype(readonly), std::shared_ptr<const int>>);

  EXPECT_EQ(*value, 0);
  EXPECT_EQ(value, readonly);
  EXPECT_EQ(registry_->get<int>("value"), value);

  auto created_readonly = registry_->getOrCreate<const std::string>("text", 3, 'x');
  EXPECT_EQ(*created_readonly, "xxx");
  EXPECT_EQ(registry_->get<std::string>("text"), created_readonly);
}

TEST_F(GetOrCreateTest, reuses_entries_created_with_set_and_set_shared)
{
  registry_->set<int>("value", 7);
  auto existing = registry_->get<int>("value");
  EXPECT_EQ(registry_->getOrCreate<int>("value", 99), existing);
  EXPECT_EQ(*existing, 7);

  auto shared = std::make_shared<std::string>("existing");
  registry_->setShared("text", shared);
  EXPECT_EQ(registry_->getOrCreate<std::string>("text", "ignored"), shared);
  EXPECT_EQ(*shared, "existing");
}

TEST_F(GetOrCreateTest, type_mismatch_preserves_entry_and_constructor_arguments)
{
  registry_->set<int>("value", 42);
  auto existing = registry_->get<int>("value");
  std::atomic<int> constructions{0};
  auto unused = std::make_unique<int>(99);

  EXPECT_THROW(
    registry_->getOrCreate<NonMovable>("value", "wrong", std::move(unused), constructions),
    std::bad_cast);

  EXPECT_EQ(registry_->get<int>("value"), existing);
  EXPECT_EQ(*existing, 42);
  ASSERT_NE(unused, nullptr);
  EXPECT_EQ(*unused, 99);
  EXPECT_EQ(constructions.load(), 0);
  EXPECT_EQ(registry_->size(), 1U);
}

TEST_F(GetOrCreateTest, constructor_failure_leaves_key_absent_and_allows_retry)
{
  int constructions = 0;
  EXPECT_THROW(
    registry_->getOrCreate<ThrowOnRequest>("value", true, constructions), std::runtime_error);
  EXPECT_FALSE(registry_->contains("value"));
  EXPECT_TRUE(registry_->empty());

  auto result = registry_->getOrCreate<ThrowOnRequest>("value", false, constructions);
  EXPECT_EQ(result, registry_->getOrCreate<ThrowOnRequest>("value", true, constructions));
  EXPECT_EQ(constructions, 2);
}

TEST_F(GetOrCreateTest, removed_entries_are_recreated_without_invalidating_existing_handles)
{
  auto first = registry_->getOrCreate<int>("value", 1);
  registry_->remove("value");
  auto second = registry_->getOrCreate<int>("value", 2);
  EXPECT_NE(first, second);
  EXPECT_EQ(*first, 1);
  EXPECT_EQ(*second, 2);
}

TEST_F(GetOrCreateTest, concurrent_creators_construct_one_object_and_share_its_identity)
{
  constexpr std::size_t count = 16;
  std::atomic<int> constructions{0};
  std::mutex gate_mutex;
  std::condition_variable gate;
  std::size_t waiting = 0;
  bool released = false;
  std::vector<std::shared_ptr<NonMovable>> results(count);
  std::vector<std::exception_ptr> failures(count);
  std::vector<std::thread> workers;
  for (std::size_t i = 0; i < count; ++i) {
    workers.emplace_back([&, i]() {
      {
        std::unique_lock<std::mutex> lock(gate_mutex);
        ++waiting;
        gate.notify_all();
        gate.wait(lock, [&]() {return released;});
      }
      try {
        results[i] = registry_->getOrCreate<NonMovable>(
          "shared", "created once", std::make_unique<int>(static_cast<int>(i)), constructions);
      } catch (...) {
        failures[i] = std::current_exception();
      }
    });
  }
  bool all_ready;
  {
    std::unique_lock<std::mutex> lock(gate_mutex);
    all_ready = gate.wait_for(lock, std::chrono::seconds(5), [&]() {return waiting == count;});
    released = true;
  }
  gate.notify_all();
  for (auto & worker : workers) {
    worker.join();
  }

  ASSERT_TRUE(all_ready);
  ASSERT_NE(results.front(), nullptr);
  EXPECT_EQ(constructions.load(), 1);
  EXPECT_EQ(registry_->size(), 1U);
  for (std::size_t i = 0; i < count; ++i) {
    EXPECT_FALSE(failures[i]);
    EXPECT_EQ(results[i], results.front());
  }
}

TEST_F(GetOrCreateTest, remapped_views_reuse_the_same_object_and_forward_move_only_arguments)
{
  component_shm::ShmView producer{registry_, {{"output", "shared/object"}}};
  component_shm::ShmView consumer{registry_, {{"input", "shared/object"}}};
  std::atomic<int> constructions{0};
  auto first = consumer.getOrCreate<NonMovable>(
    "input", "consumer first", std::make_unique<int>(42), constructions);
  auto unused = std::make_unique<int>(99);
  auto second = producer.getOrCreate<NonMovable>(
    "output", "producer second", std::move(unused), constructions);

  EXPECT_EQ(first, second);
  EXPECT_EQ(first, registry_->get<NonMovable>("shared/object"));
  EXPECT_FALSE(registry_->contains("input"));
  EXPECT_FALSE(registry_->contains("output"));
  EXPECT_NE(unused, nullptr);
  EXPECT_EQ(constructions.load(), 1);

  EXPECT_THROW(consumer.getOrCreate<int>("input", 7), std::bad_cast);
  EXPECT_EQ(registry_->get<NonMovable>("shared/object"), first);
}

TEST_F(GetOrCreateTest, view_without_remapping_uses_the_original_key)
{
  component_shm::ShmView view{registry_};
  auto value = view.getOrCreate<std::string>("original", "payload");
  EXPECT_EQ(value, registry_->get<std::string>("original"));
  EXPECT_EQ(*value, "payload");
}

}  // namespace
