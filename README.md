# component_shm

This repository contains three ROS 2 packages for sharing typed data and signals between
components in the same process:

- [`component_shm`](component_shm/README.md) provides the ROS-independent,
  thread-safe registry and per-component remapping views.
- [`component_shm_ros`](component_shm_ros/README.md) creates remapping views
  from explicitly declared ROS 2 parameters.
- [`component_shm_signal`](component_shm_signal/README.md) provides typed,
  synchronous C++ signals with scoped subscriptions. Signals can be stored in
  the registry and triggered explicitly by applications.

The registry is intentionally process-local. It does not provide
inter-process shared memory, serialization, discovery, or transport.

## Repository layout

```text
component_shm/
├── component_shm/         # Core registry and ShmView
├── component_shm_ros/     # ROS parameter adapter
└── component_shm_signal/  # Typed synchronous signals
```

All packages support ROS 2 Humble and newer distributions listed in the CI
matrix.

## Quick example

Component code uses stable local keys and does not need to know the registry
keys selected by its deployment configuration:

```cpp
#include <vector>

#include "component_shm_ros/ros_shm_view.hpp"

auto view = component_shm_ros::createRosShmView(
  node->get_node_parameters_interface(),
  {"input", "output"});

auto input = view.get<std::vector<double>>("input");
view.set<std::vector<double>>("output", *input);
```

This declares the read-only string parameters
`component_shm.input` and `component_shm.output`. They can select different
shared entries without changing the component code:

```yaml
processor:
  ros__parameters:
    component_shm.input: "sensors/front"
    component_shm.output: "results/processed"
```

The view resolves `input` to `sensors/front` for the read and `output` to
`results/processed` for the write. Without overrides, each parameter defaults
to its original local key.
