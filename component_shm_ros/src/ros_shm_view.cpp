// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#include "component_shm_ros/ros_shm_view.hpp"

#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <rcl_interfaces/msg/parameter_descriptor.hpp>
#include <rclcpp/parameter.hpp>
#include <rclcpp/parameter_value.hpp>

namespace component_shm_ros
{

component_shm::ShmView createRosShmView(
  const rclcpp::node_interfaces::NodeParametersInterface::SharedPtr & parameters,
  const std::vector<std::string> & keys,
  RosShmViewOptions options)
{
  if (!parameters) {
    throw std::invalid_argument("component_shm_ros requires a parameter interface");
  }
  if (!options.shm) {
    throw std::invalid_argument("component_shm_ros requires a SharedMemory instance");
  }

  rcl_interfaces::msg::ParameterDescriptor descriptor;
  descriptor.read_only = true;

  std::unordered_set<std::string> unique_keys;
  unique_keys.reserve(keys.size());

  for (const auto & key : keys) {
    if (key.empty()) {
      throw std::invalid_argument("component_shm_ros keys must not be empty");
    }
    if (!unique_keys.insert(key).second) {
      throw std::invalid_argument("component_shm_ros duplicate key: " + key);
    }
  }

  std::unordered_map<std::string, std::string> remappings;
  remappings.reserve(keys.size());

  for (const auto & key : keys) {
    const auto parameter_name = options.parameterPrefix + key;
    std::string mapped_key;

    if (options.declareParameters) {
      const auto & value = parameters->declare_parameter(
        parameter_name, rclcpp::ParameterValue{key}, descriptor);
      mapped_key = value.get<std::string>();
    } else {
      mapped_key = parameters->get_parameter(parameter_name).as_string();
    }

    remappings.emplace(key, std::move(mapped_key));
  }

  return component_shm::ShmView{std::move(options.shm), std::move(remappings)};
}

}  // namespace component_shm_ros
