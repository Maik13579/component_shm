# component_shm_ros

`component_shm_ros` creates a `component_shm::ShmView` from fixed local keys
and ROS 2 string parameters. It is a startup configuration adapter: the
returned view owns the selected shared registry, while the ROS parameter
interface is not retained. All view operations, including `getOrCreate<T>()`,
use the configured registry keys. See the
[core API](../component_shm/README.md#atomic-initialization)
for atomic initialization shared by producers and consumers.

## Declaring remapping parameters

```cpp
#include <vector>

#include "component_shm_ros/ros_shm_view.hpp"

auto view = component_shm_ros::createRosShmView(
  node->get_node_parameters_interface(),
  {"input", "output"});

auto input = view.get<std::vector<double>>("input");
view.set<std::vector<double>>("output", *input);
```

The default prefix is `component_shm.`, so this declares:

```text
component_shm.input  = "input"
component_shm.output = "output"
```

The parameters are statically typed strings and marked read-only. Launch-file
and YAML overrides are applied when they are declared, but runtime changes are
rejected.

For example:

```yaml
processor:
  ros__parameters:
    component_shm.input: "sensors/front"
    component_shm.output: "results/processed"
```

The component continues to use only `input` and `output`; the returned view
redirects those operations to the configured shared registry keys.

Every requested key appears in `view.getRemappings()`, including keys that
retain their identity mapping. Slash characters are preserved, so the key
`/camera/image` uses the parameter name `component_shm./camera/image`.

## Options

The parameter prefix is concatenated exactly. An empty prefix uses the local
key itself as the parameter name:

```cpp
component_shm_ros::RosShmViewOptions options;
options.parameterPrefix = "processor.";

auto view = component_shm_ros::createRosShmView(
  node->get_node_parameters_interface(),
  {"input"},
  std::move(options));
```

Pass a registry when the process-global instance is not appropriate:

```cpp
component_shm_ros::RosShmViewOptions options;
options.shm = my_shared_memory;
```

To work with a node configured to declare parameter overrides automatically,
disable declaration and read its existing parameters instead:

```cpp
component_shm_ros::RosShmViewOptions options;
options.declareParameters = false;

auto view = component_shm_ros::createRosShmView(
  node->get_node_parameters_interface(),
  {"input"},
  std::move(options));
```

Existing-parameter mode throws if a requested parameter is missing, unset, or
not a string. Because the adapter did not declare those parameters, their
read-only policy is controlled by the declaring node.

## Invalid configuration

The factory rejects null parameter or shared-memory pointers, empty keys, and
duplicate keys. ROS parameter exceptions are propagated when declaration or
lookup fails.
