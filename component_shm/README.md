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
- `waitFor(key, timeout)` returns whether availability was observed before timeout
  or cancellation. The default timeout waits indefinitely.
- `waitForAsync(key)` returns a shared notification future, ready immediately if
  the key already exists.
- `waitForChange(key, timeout)` waits for the next successful publication, even if
  the key exists. Timeout and cancellation return `false`.
- `waitForChangeAsync(key)` returns a shared notification for the next publication.
- `cancelWaits(key)` cancels that key's pending request for all consumers and
  returns whether one existed.
- `cancelAllWaits()` cancels all pending requests and returns the number of
  affected keys, rather than the number of consumers.
- `remove(key)` erases one stored key without cancelling or completing waits.
- `clear()` erases all stored entries without cancelling or completing waits.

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

## Waiting for keys

Waiting observes registry publications without retrieving or retaining the data.
The methods have no type parameter; use `get<T>()` separately when data is needed.

```cpp
using namespace std::chrono_literals;

if (view.waitFor("input", 2s)) {
  auto input = view.get<std::vector<double>>("input");
}

auto changed = view.waitForChangeAsync("input");
// The application continues while another thread publishes the next value.
if (changed->wait_for(2s) == std::future_status::ready) {
  changed->get();  // Successful notification, or throws component_shm::WaitCancelled.
}
```

`WaitHandle` is `std::shared_ptr<const std::shared_future<void>>`. Pending
availability and next-publication waits for the same key share that handle.
Availability returns an already-ready handle when the key exists; it does not
join a pending change wait in that case. A completed request is removed from the
pending map, and later change waits register a new request.

Every successful `set()` or `setShared()` counts as a publication, including an
identical value or pointer. `getOrCreate()` publishes only when it inserts a new
entry. Failed writes, in-place mutations through retrieved pointers, `remove()`,
and `clear()` do not complete waits. An availability notification records that
an entry existed; it does not reserve it. A later `get<T>()` can observe a
replacement, a type mismatch, or a missing key.

Blocking waits wrap the same asynchronous mechanism and occupy the calling
thread. The producer must be able to make progress independently. Their timeout
is `std::chrono::nanoseconds`, accepting integral durations such as seconds and
milliseconds. The default `nanoseconds::max()` waits indefinitely; zero or
negative durations perform a nonblocking readiness check. A timeout affects only
that caller. The shared request remains pending and can be reused until a write,
explicit cancellation, or registry destruction settles it.

Cancellation completes the future with `WaitCancelled`. Its `wait()` or
`wait_for()` then observes readiness; call `get()` to distinguish cancellation
from successful publication. Blocking `waitFor()` and `waitForChange()` return
`false` for timeout or `WaitCancelled`. Unexpected errors propagate. Cancellation
leaves stored objects unchanged and permits new waits to register immediately.
Destroying the registry cancels outstanding requests; future handles do not keep
the registry alive. Keep the registry alive while calling its methods, including
blocking waits.

There is one pending request per distinct missing or watched key. Pending
requests do not appear in `size()`, `keys()`, or `contains()`. Requests for keys
that never arrive remain until explicit cancellation or destruction. The registry
uses no polling, worker threads, or application callbacks for notifications.
Promise completion happens after releasing the registry lock.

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

`ShmView` exposes the typed registry operations and all six waiting and
cancellation methods. Each function resolves the local key once, then delegates
to the underlying `SharedMemory`. Later remapping changes do not move a registered
wait to another key. `cancelWaits(key)` uses the mapping at cancellation time.
`cancelAllWaits()` affects all pending requests in the shared registry, including
keys used by other views. The view also
exposes `size()`, `empty()`, and `keys()` for inspecting the full underlying
registry. `keys()` returns stored registry keys, not local remapping aliases.
`setRemappings()` replaces the full local remapping table, and
`getRemappings()` returns a copy for logging, inspection, or reuse by external
configuration loaders.

## Thread safety

`SharedMemory` uses a `std::shared_mutex` around the global registry. Read-only
operations use shared locks so multiple readers can run concurrently. Modifying
operations use exclusive locks so `set()`, `setShared()`, `getOrCreate()`,
`remove()`, and `clear()` cannot race each other. Wait registration uses the same
lock as publication, preventing missed notifications between lookup and
registration. Cancellation detaches requests under that lock and completes them
after unlocking.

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
