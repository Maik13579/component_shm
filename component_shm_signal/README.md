# component_shm_signal

`component_shm_signal` provides header-only, synchronous C++17 signals for
in-process coordination. Each signal owns an ordered list of callback
registrations. Applications can share a signal through `component_shm`, or use
it independently of ROS and the registry.

## Basic usage

```cpp
#include <string>

#include "component_shm_signal/signal.hpp"

using UpdateSignal = component_shm_signal::Signal<const std::string &, int>;
UpdateSignal signal;

auto subscription = signal.subscribe(
  [](const std::string & key, int generation) {
    // Record pending work, or notify an application-owned worker.
  });

signal.trigger("input_cloud", 42);
subscription.disconnect();
```

Use `Signal<>` for callbacks without arguments. Keep the returned subscription
alive: its destructor disconnects the callback. An empty callback throws
`std::invalid_argument`. The signal is noncopyable and nonmovable; use
`std::shared_ptr` to share it.

`Subscription` is default-constructible and move-only. `connected()` reports
whether it is still registered with a live signal. `disconnect()` is idempotent
and does not wait for in-flight callbacks. Move assignment disconnects the
previously owned registration. A subscription can safely outlive its signal.

## Sharing through component_shm

```cpp
#include <memory>
#include <string>

#include "component_shm/shm_view.hpp"
#include "component_shm_signal/signal.hpp"

using UpdateSignal = component_shm_signal::Signal<const std::string &, int>;
auto registry = std::make_shared<component_shm::SharedMemory>();
component_shm::ShmView producer{registry, {{"ready", "camera/ready"}}};
component_shm::ShmView consumer{registry, {{"updates", "camera/ready"}}};

// The consumer may start before the producer creates the signal.
auto signal = consumer.getOrCreate<UpdateSignal>("updates");
auto subscription = signal->subscribe(
  [&consumer](const std::string & key, int generation) {
    auto current = consumer.get<int>(key);
    // current is the latest stored value, which may be newer than generation
    // when multiple producers write concurrently.
  });

producer.set<int>("frame", 42);
auto producer_signal = producer.getOrCreate<UpdateSignal>("ready");
producer_signal->trigger("frame", 42);
```

Both sides use the same `Signal<Args...>` type and resolve their local keys to
the same registry key. `getOrCreate<UpdateSignal>()` constructs the signal once
and returns that same object to concurrent callers, whichever component starts
first. Existing entries of another type throw `std::bad_cast`. A signal emitted
before a consumer subscribes is still missed; initialization does not replay
notifications.

`setShared()` can also register an existing signal object, and
`get<UpdateSignal>()` retrieves it. Registry writes do not trigger signals
automatically. Registry remapping selects the signal object; it does not transform arguments passed to `trigger()`.
Keep a stored signal stable: replacing its registry entry leaves existing
consumers subscribed to the original signal. Removing the entry does not
invalidate a signal still owned through shared pointers.

## Dispatch and concurrency

- `trigger()` invokes callbacks on the calling thread in registration order.
  It returns only after all eligible callbacks finish. Callbacks should be
  short and nonblocking when producer latency matters.
- Callback registration takes an immutable list snapshot. Registration during
  a trigger affects subsequent snapshots; existing dispatch uses its original
  order. Disconnected entries are checked immediately before invocation and
  skipped, including when an earlier callback disconnects a later one.
- No signal mutex is held while user callbacks run. Callbacks can subscribe,
  disconnect themselves or other subscriptions, and recursively trigger the
  signal. Applications must bound their recursion.
- Concurrent triggers may invoke the same callback concurrently. There is no
  ordering guarantee between triggers. Protect callback-owned state as needed.
  Operations on the same subscription handle require external synchronization;
  distinct handles can be used concurrently.
- Disconnection cannot stop an invocation that has already checked its
  connected flag. Such an invocation may complete after `disconnect()` returns.
  The callback object stays alive during that invocation. This does not extend
  the lifetime of objects captured by raw pointer or reference: use weak/shared
  ownership or application-level synchronization where needed.
- All eligible callbacks run even if one throws. After dispatch, `trigger()`
  rethrows the first captured exception, including non-standard exceptions.
- As with other C++ objects, keep the signal alive during calls to its methods.

The signal creates no background threads, queues, or futures. Applications can
enqueue work or wake their own worker inside a callback. If a callback launches
asynchronous work, that application owns thread shutdown and argument lifetimes.

## Argument and efficiency tradeoffs

`Signal<Args...>` accepts copyable value arguments and lvalue references.
Rvalue-reference arguments and move-only value arguments are rejected at compile
time because one value cannot be moved independently to multiple listeners.

Value arguments are copied for each callback. Use `const T &` to borrow data
during synchronous dispatch, or `std::shared_ptr<const T>` for inexpensive shared
ownership that a callback can retain. A reference to a move-only object is also
supported. Callbacks that schedule later work must copy borrowed data or obtain
their own ownership before returning. As with C++17 `std::function`, callable
objects must be copy-constructible.

The template implementation lives in the header, so different argument lists add
template instantiations and compile time. Registration builds a replacement
callback list and prunes expired registrations. Triggering copies one shared
snapshot pointer and visits its weak entries without allocating a new list or
copying callback objects. Disconnection marks its registration inactive and
releases ownership without allocating. Expired list entries are pruned on the
next registration; their callback captures are released as soon as the handle
and any in-flight invocation release them.
