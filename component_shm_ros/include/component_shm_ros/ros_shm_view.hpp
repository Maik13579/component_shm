// Copyright 2026 Maik Knof
// SPDX-License-Identifier: Apache-2.0

#ifndef COMPONENT_SHM_ROS__ROS_SHM_VIEW_HPP_
#define COMPONENT_SHM_ROS__ROS_SHM_VIEW_HPP_

#include <memory>
#include <string>
#include <vector>

#include <rclcpp/node_interfaces/node_parameters_interface.hpp>

#include "component_shm/shared_memory.hpp"
#include "component_shm/shm_view.hpp"

namespace component_shm_ros
{

/// @brief Options controlling how createRosShmView obtains its remappings.
struct RosShmViewOptions
{
  /// @brief Prefix prepended verbatim to every local key to form its parameter name.
  std::string parameterPrefix{"component_shm."};

  /// @brief Declare read-only parameters when true; otherwise read existing parameters.
  bool declareParameters{true};

  /// @brief Registry used by the returned view.
  std::shared_ptr<component_shm::SharedMemory> shm{
    component_shm::SharedMemory::instance()};
};

/// @brief Create a ShmView whose fixed local keys are remapped through ROS parameters.
component_shm::ShmView createRosShmView(
  const rclcpp::node_interfaces::NodeParametersInterface::SharedPtr & parameters,
  const std::vector<std::string> & keys,
  RosShmViewOptions options = {});

}  // namespace component_shm_ros

#endif  // COMPONENT_SHM_ROS__ROS_SHM_VIEW_HPP_
