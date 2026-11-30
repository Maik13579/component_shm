// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <rclcpp/rclcpp.hpp>

#include "component_shm/shared_memory.hpp"
#include "component_shm_ros/ros_shm_view.hpp"

namespace
{

class RosShmViewTest : public ::testing::Test
{
protected:
  static void SetUpTestSuite()
  {
    int argc = 0;
    char ** argv = nullptr;
    rclcpp::init(argc, argv);
  }

  static void TearDownTestSuite()
  {
    rclcpp::shutdown();
  }

  static std::shared_ptr<rclcpp::Node> makeNode()
  {
    return makeNode(rclcpp::NodeOptions{});
  }

  static std::shared_ptr<rclcpp::Node> makeNode(rclcpp::NodeOptions options)
  {
    static std::size_t next_id = 0;
    return std::make_shared<rclcpp::Node>(
      "component_shm_ros_test_" + std::to_string(next_id++), std::move(options));
  }
};

TEST_F(RosShmViewTest, declares_read_only_parameters_with_identity_defaults)
{
  const auto node = makeNode();
  const auto parameters = node->get_node_parameters_interface();

  const auto view = component_shm_ros::createRosShmView(
    parameters, {"input", "/camera/image"});

  EXPECT_EQ(
    view.getRemappings(),
    (std::unordered_map<std::string, std::string>{
      {"input", "input"}, {"/camera/image", "/camera/image"}}));
  EXPECT_EQ(node->get_parameter("component_shm.input").as_string(), "input");
  EXPECT_EQ(
    node->get_parameter("component_shm./camera/image").as_string(), "/camera/image");

  const auto descriptors = parameters->describe_parameters(
    {"component_shm.input", "component_shm./camera/image"});
  ASSERT_EQ(descriptors.size(), 2U);
  EXPECT_TRUE(descriptors[0].read_only);
  EXPECT_TRUE(descriptors[1].read_only);
}

TEST_F(RosShmViewTest, applies_parameter_overrides_during_declaration)
{
  rclcpp::NodeOptions node_options;
  node_options.parameter_overrides(
    {rclcpp::Parameter{"component_shm.input", "sensors/front"}});
  const auto node = makeNode(node_options);

  const auto view = component_shm_ros::createRosShmView(
    node->get_node_parameters_interface(), {"input"});

  EXPECT_EQ(view.resolveKey("input"), "sensors/front");
}

TEST_F(RosShmViewTest, declaration_rejects_non_string_parameter_overrides)
{
  rclcpp::NodeOptions node_options;
  node_options.parameter_overrides(
    {rclcpp::Parameter{"component_shm.input", 5}});
  const auto node = makeNode(node_options);

  EXPECT_ANY_THROW(
    component_shm_ros::createRosShmView(
      node->get_node_parameters_interface(), {"input"}));
}

TEST_F(RosShmViewTest, declared_parameters_cannot_be_changed)
{
  const auto node = makeNode();
  const auto parameters = node->get_node_parameters_interface();
  const auto view = component_shm_ros::createRosShmView(parameters, {"input"});

  const auto results = parameters->set_parameters(
    {rclcpp::Parameter{"component_shm.input", "changed"}});

  ASSERT_EQ(results.size(), 1U);
  EXPECT_FALSE(results.front().successful);
  EXPECT_EQ(view.resolveKey("input"), "input");
}

TEST_F(RosShmViewTest, concatenates_custom_prefix_exactly)
{
  const auto node = makeNode();
  component_shm_ros::RosShmViewOptions options;
  options.parameterPrefix = "processor/";

  const auto view = component_shm_ros::createRosShmView(
    node->get_node_parameters_interface(), {"input"}, std::move(options));

  EXPECT_TRUE(node->has_parameter("processor/input"));
  EXPECT_EQ(view.resolveKey("input"), "input");
}

TEST_F(RosShmViewTest, accepts_an_empty_prefix)
{
  const auto node = makeNode();
  component_shm_ros::RosShmViewOptions options;
  options.parameterPrefix.clear();

  const auto view = component_shm_ros::createRosShmView(
    node->get_node_parameters_interface(), {"input"}, std::move(options));

  EXPECT_TRUE(node->has_parameter("input"));
  EXPECT_EQ(view.resolveKey("input"), "input");
}

TEST_F(RosShmViewTest, uses_the_requested_shared_memory)
{
  const auto node = makeNode();
  auto shm = std::make_shared<component_shm::SharedMemory>();
  component_shm_ros::RosShmViewOptions options;
  options.shm = shm;

  auto view = component_shm_ros::createRosShmView(
    node->get_node_parameters_interface(), {"output"}, std::move(options));
  view.set<int>("output", 7);

  EXPECT_EQ(*shm->get<int>("output"), 7);
}

TEST_F(RosShmViewTest, reads_parameters_that_are_already_declared)
{
  rclcpp::NodeOptions node_options;
  node_options
  .automatically_declare_parameters_from_overrides(true)
  .parameter_overrides(
    {rclcpp::Parameter{"component_shm.input", "existing/global_input"}});
  const auto node = makeNode(node_options);

  component_shm_ros::RosShmViewOptions options;
  options.declareParameters = false;
  const auto view = component_shm_ros::createRosShmView(
    node->get_node_parameters_interface(), {"input"}, std::move(options));

  EXPECT_EQ(view.resolveKey("input"), "existing/global_input");
}

TEST_F(RosShmViewTest, existing_parameter_mode_rejects_missing_parameters)
{
  const auto node = makeNode();
  component_shm_ros::RosShmViewOptions options;
  options.declareParameters = false;

  EXPECT_ANY_THROW(
    component_shm_ros::createRosShmView(
      node->get_node_parameters_interface(), {"missing"}, std::move(options)));
}

TEST_F(RosShmViewTest, existing_parameter_mode_rejects_non_string_parameters)
{
  rclcpp::NodeOptions node_options;
  node_options
  .automatically_declare_parameters_from_overrides(true)
  .parameter_overrides({rclcpp::Parameter{"component_shm.input", 5}});
  const auto node = makeNode(node_options);

  component_shm_ros::RosShmViewOptions options;
  options.declareParameters = false;
  EXPECT_ANY_THROW(
    component_shm_ros::createRosShmView(
      node->get_node_parameters_interface(), {"input"}, std::move(options)));
}

TEST_F(RosShmViewTest, rejects_invalid_factory_inputs)
{
  const auto node = makeNode();
  const auto parameters = node->get_node_parameters_interface();

  rclcpp::node_interfaces::NodeParametersInterface::SharedPtr null_parameters;
  EXPECT_THROW(
    component_shm_ros::createRosShmView(null_parameters, {"input"}),
    std::invalid_argument);

  component_shm_ros::RosShmViewOptions null_shm_options;
  null_shm_options.shm.reset();
  EXPECT_THROW(
    component_shm_ros::createRosShmView(parameters, {"input"}, std::move(null_shm_options)),
    std::invalid_argument);

  EXPECT_THROW(
    component_shm_ros::createRosShmView(parameters, {""}),
    std::invalid_argument);
  EXPECT_THROW(
    component_shm_ros::createRosShmView(parameters, {"duplicate", "duplicate"}),
    std::invalid_argument);
  EXPECT_FALSE(node->has_parameter("component_shm.duplicate"));
}

TEST_F(RosShmViewTest, get_or_create_uses_parameter_resolved_keys)
{
  rclcpp::NodeOptions node_options;
  node_options.parameter_overrides(
    {rclcpp::Parameter{"component_shm.local", "shared/value"}});
  const auto node = makeNode(node_options);
  auto registry = std::make_shared<component_shm::SharedMemory>();
  component_shm_ros::RosShmViewOptions options;
  options.shm = registry;
  auto view = component_shm_ros::createRosShmView(
    node->get_node_parameters_interface(), {"local"}, options);

  auto first = view.getOrCreate<std::string>("local", "created");
  EXPECT_EQ(first, registry->get<std::string>("shared/value"));
  EXPECT_EQ(first, view.getOrCreate<std::string>("local", "ignored"));
  EXPECT_EQ(*first, "created");
  EXPECT_FALSE(registry->contains("local"));
}

}  // namespace
