# Host window presentation

`<nvn2maleoon/window.hpp>` provides 36 C++17 source functions using the
existing [queue](queue.md). The host supplies target allocation, surface
management, color handling and the presentation implementation. This
module does not create a native window or swapchain. It associates each
acquired target with a real queue submission and gates presentation on
the backend's wait result.

## Register the host

A `WindowTexture` names a color serial and its width and height. Supply a
nonempty array of unique nonzero serials with equal, nonzero dimensions.
The builder copies this list. The active count selects a prefix of that
array. It defaults to the entire list. Store the list in your application's
window state to map a returned index to a target when recording a pass.

```cpp
#include <nvn2maleoon/window.hpp>

nvn2maleoon::Status makeWindow(const nvn2maleoon::api::Device& device,
                              const nvn2maleoon::api::WindowHost& callbacks,
                              const nvn2maleoon::api::WindowTextures& images,
                              nvn2maleoon::api::Window& out) {
    using namespace nvn2maleoon::api;
    WindowBuilder builder{};
    auto rc = nvnWindowBuilderSetDevice(builder, device);
    if (rc != NX_MLN_OK) return rc;
    rc = nvnWindowBuilderSetTextures(builder, images);
    if (rc != NX_MLN_OK) return rc;
    rc = nvnWindowBuilderSetNativeWindow(builder, callbacks);
    if (rc != NX_MLN_OK) return rc;
    return nvnWindowInitialize(out, builder);
}
```

A builder holds a weak device reference. An initialized window retains
the device and snapshots the callbacks, target list and settings. The
`user` pointer is borrowed. Keep its storage, the backend and every host
resource alive until the last successful return and window finalization.

| Callback | Host contract |
|---|---|
| `acquire` | Choose one available target from the supplied active prefix within the given timeout. Only success transfers a lease. Return the exact serial and dimensions |
| `present` | Accept a single handoff of the completed target and honor the validated settings. A successful handoff transfers presentation responsibility to the host. Any other result means the handoff failed |
| `release` | Accept the exact acquired target and a flag indicating successful handoff. Return OK only after the lease may be discarded. A failure retains ownership for a later release attempt |
| `validate` | Check the complete proposed settings without side effects. Return `NX_MLN_UNSUPPORTED` for options the host cannot honor. Required for non-default settings |

The first three callbacks are mandatory. A callback may borrow the input
records only for its duration. Copy records needed by later host work.
Do not throw after acquiring a resource or accepting a handoff. Exceptions
are reported as driver errors. The host must keep asynchronously presented
resources protected even after the backend has completed its draw.

## Frame sequence

1. Create the device and its queue. Initialize the window with an empty
   output handle. `nvnQueueAcquireTexture(queue, window, timeoutNs, index)`
   checks the exact queue. `nvnWindowAcquireTexture(window, timeoutNs, index)`
   resolves the device's single live queue. A failed acquisition leaves the
   caller's index unchanged.
2. Build a command buffer with `NxMlnTargetPass::color`, `width` and
   `height` taken from the selected `WindowTexture`. Submit it once using
   `nvnQueueSubmitCommands`. A different target or size is rejected before
   backend recording begins. Earlier submissions cannot satisfy this lease.
3. Call `nvnQueuePresentTexture(queue, window, index, timeoutNs)` on that
   queue. It waits on the actual ticket unless a finish, flush or sync wait
   has already observed completion. Only successful GPU completion of the
   matching submission can invoke the host's presentation callback.
4. After the handoff attempt, the host receives a release request.
   The queue stays reserved until release succeeds. A subsequent acquire
   starts a new frame.

One window target can be outstanding on a queue. This keeps later
recordings from overwriting the backend's completed image before the
host returns it. The host may rotate among all active images across frames.
A second queue wrapping the same backend object cannot take over.

## Timeouts and release

| Observation | Next operation |
|---|---|
| Acquisition timeout before a lease exists | Retry acquire |
| GPU timeout, busy or retryable wait error | Retry present or wait on the same ticket. The handoff has not run |
| Terminal GPU writeback failure or device loss | The handoff is skipped. The target is returned with `presented=false` |
| Host handoff failure | The failed handoff is never repeated. After release, acquire a new frame to try another presentation |
| Host release timeout or other return error | Retry the same present call. It retries only release and then reports the original handoff or GPU result |

The timeout parameter of present applies to the GPU wait. Model an
asynchronous surface handoff by returning OK from `present` once
accepted, then returning busy or timeout from `release` until retirement.
A host `present` callback that returns timeout itself has **declined**
the handoff. Once its release succeeds, a new acquisition is necessary.
`nvnQueueFlush` polls an existing GPU ticket with zero timeout. It never
resubmits commands or calls presentation callbacks.

`releaseWindowTexture(window)` explicitly discards an acquired lease
without presenting it. A pending GPU ticket blocks discard. Finish or
wait first. `nvnWindowFinalize` also attempts to discard any remaining
lease and preserves the window on failure. A malformed target returned
by a successful acquisition is handed back unchanged. If that return
fails, retry with `releaseWindowTexture` or finalize.

The queue retains an acquired window even if its last external handle
was accidentally reset. Use `recoverAcquiredWindow(queue, emptyWindow)`
to retrieve it. If necessary, first recover the original queue through
`nvnQueueInitialize` on its original device. Concurrent or reentrant calls
on active contexts return busy. Serialize modifications to each individual
handle variable.

## Crop, interval and color

The initial crop spans the entire target, the interval defaults to 1 and
color handling defaults to the host. Only idle windows can change settings
or the active prefix. Crops use unsigned pixel coordinates and must have
positive dimensions entirely within the target. The library passes the
validated rectangle and interval to the host unchanged.

Color space is chosen on the builder. Optional content light levels
and mastering display metadata can also be updated between frames.
A disengaged optional clears metadata. Display primaries are normalized
xy pairs for red, green, blue and white. Light levels and luminance use
cd/m². The library checks finite values, coordinate ranges and ordering.
The host validator must confirm format, display, metadata and color-space
compatibility. The library performs no conversion, tone mapping or HDR
capability detection. Accepted options are delivered in
`WindowPresentation::settings` alongside the serial and ticket.

Without a validator, any non-default crop, interval, color space or HDR
metadata is unsupported. An active prefix is enforced directly by the
library. Builder edits can be staged before a host is attached. Final
validation occurs at initialization and on each live setting change.
Rejected updates preserve the prior configuration.

## Host verification

Build from the source tree using an existing build directory.

```sh
c++ -std=c++17 -Iinclude -Inative src/window.cpp src/queue.cpp src/device.cpp \
    src/commands.cpp src/null.cpp tests/window.cpp -o build/window-test
build/window-test
build/window-test --list
```

The test uses a host callback fixture and a controlled backend wrapping
`NullBackend`. It checks all 18 window builder functions, 16 window functions
and both queue texture functions. The [queue test](queue.md) also lists
`nvnQueueFlush`. The checks cover callback values, wrong dimensions,
wrong queues, stale tickets, partial failures, retries, reentry and recovery.
They do not measure display output or native presentation behavior.
