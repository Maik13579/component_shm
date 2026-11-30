# component_shm

`component_shm` is a lightweight, thread-safe, type-erased shared data registry
for ROS 2 composable nodes running in the same process. It gives components a
typed API while storing values internally as `std::shared_ptr<void>` with
`std::type_index` metadata.

## In-process only

This package does not provide inter-process shared memory. Data is shared only
between components loaded into the same process. Components in different
processes, containers, or machines need ROS topics, services, actions, or a
separate inter-process shared-memory transport.

## Minimal usage

`component_shm::SharedMemory` is the process-global registry:

```cpp
#include "component_shm/shared_memory.hpp"

auto shm = component_shm::SharedMemory::instance();

shm->set<std::string>("status", "ready");
auto status = shm->get<std::string>("status");
```

`SharedMemory::instance()` returns the same shared registry object to every
caller in the process. Reads use `std::shared_lock<std::shared_mutex>` and
writes use `std::unique_lock<std::shared_mutex>`.

## API overview

`SharedMemory` owns the process-global key-value registry.

- `SharedMemory::instance()` returns the process-local registry.
- `set<T>(key, value)` stores a value with type metadata.
- `setShared<T>(key, value)` stores an existing non-null `std::shared_ptr<T>`.
- `getOrCreate<T>(key, constructor_args...)` atomically returns an existing object
  or constructs and stores one, returning `std::shared_ptr<T>`.
- `get<T>(key)` returns `std::shared_ptr<T>` and throws when the key is missing
  or the stored type does not match.
- `tryGet<T>(key)` returns `nullptr` instead of throwing for missing keys or
  type mismatches.
- `contains(key)` checks whether any value exists for the key.
- `size()` returns the number of stored entries.
- `empty()` checks whether the registry has no entries.
- `keys()` returns a snapshot of all keys in unspecified order.
- `containsTyped<T>(key)` checks whether the key exists with exactly type `T`.
- `remove(key)` erases one key.
- `clear()` erases all registry entries.

Stored values are type-erased internally. Public access remains typed, so a
value stored as `int` must be retrieved as `int`.

## Atomic initialization

Use `getOrCreate<T>()` when multiple components may initialize the same shared
object, regardless of startup order:

```cpp
auto shm = component_shm::SharedMemory::instance();
auto first = shm->getOrCreate<std::vector<double>>("buffer", 1024, 0.0);
auto second = shm->getOrCreate<std::vector<double>>("buffer", 2048, 1.0);
// first == second; the original vector still has 1024 elements initialized to 0.0.
```

A missing entry is constructed directly from perfectly forwarded arguments, so
non-copyable and non-movable objects are supported. Existing matching objects are
returned without reconstruction or consuming constructor arguments. A different
stored type throws `std::bad_cast` without replacement. Constructor failures
leave the key absent so another call can retry. Top-level cv qualifiers are
handled like `get<T>()`.

The lookup, construction, and insertion share one exclusive lock. Concurrent
callers for the same missing key construct one instance and receive pointers to
that same object. Constructors must not reenter the same registry. The returned
pointer keeps the object alive even if its entry is later removed or replaced;
a subsequent call after removal can create a new instance.

## ShmView remapping

`component_shm::ShmView` adds per-component key remapping:

```cpp
#include "component_shm/shm_view.hpp"

component_shm::ShmView view;
view.addRemapping("input_cloud", "slam/global_cloud");

view.set<int>("input_cloud", 42);
auto value = view.get<int>("input_cloud");
```

For a point-cloud component, a local key can map to a shared global key:

```cpp
component_shm::ShmView view;

view.addRemapping("input_cloud", "slam/global_cloud");

auto cloud = view.get<pcl::PointCloud<pcl::PointXYZ>>("input_cloud");
```

A complete remapping table can also be supplied during construction. This is
useful for configuration adapters that return a ready-to-use view by value:

```cpp
auto shm = component_shm::SharedMemory::instance();
component_shm::ShmView view{
  shm,
  {{"input_cloud", "slam/global_cloud"}}};
```

Remappings are local to the view. Different components can resolve the same
local key to different global keys while sharing the same `SharedMemory`
instance.

`ShmView` exposes `set<T>()`, `setShared<T>()`, `getOrCreate<T>()`, `get<T>()`,
`tryGet<T>()`, `contains()`, `containsTyped<T>()`, and `remove()`. Each function resolves the
local key first and then delegates to the underlying `SharedMemory`. It also
exposes `size()`, `empty()`, and `keys()` for inspecting the full underlying
registry. `keys()` returns stored registry keys, not local remapping aliases.
`setRemappings()` replaces the full local remapping table, and
`getRemappings()` returns a copy for logging, inspection, or reuse by external
configuration loaders.

## Thread safety

`SharedMemory` uses a `std::shared_mutex` around the global registry. Read-only
operations use shared locks so multiple readers can run concurrently. Modifying
operations use exclusive locks so `set()`, `setShared()`, `getOrCreate()`,
`remove()`, and `clear()` cannot race each other.

`ShmView` has its own `std::shared_mutex` for remappings. It resolves the local
key, releases the remapping lock, and then calls `SharedMemory`, which manages
the data lock.

## Limitations

- In-process only; no cross-process or cross-machine sharing.
- Values must be retrieved with the exact stored C++ type.
- No serialization, history, QoS, or ROS graph integration.
- No automatic cleanup by component lifecycle; remove or clear keys explicitly
  when ownership semantics require it.
- Stored objects are shared by pointer, so callers must still coordinate
  mutation of the object contents if they modify a retrieved value in place.
