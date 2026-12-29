# Queue submission and fences

`<nvn2maleoon/queue.hpp>` provides 18 C++17 source functions in
`nvn2maleoon::api`. Link `src/queue.cpp` with the command and device
implementations. A queue submits one ready `CommandBuffer` directly to the
device's borrowed `Backend`. The backend owns the physical queue and assigns
the actual submission ticket. The host owns resource lifetimes.

## Recording owner

Create a `QueueBuilder`, associate a live device and call
`nvnQueueInitialize` with an empty `Queue`. The builder holds a weak device
reference. Construction and `nvnQueueBuilderSetDefaults` clear the device
and flags. Only zero flags are supported. The live queue and each live
`Sync` retain their device. Both must be finalized before device release.

One live queue may use a particular `Backend` object, even if another
`Device` wraps that same object. Distinct backend objects that borrow the
same physical queue cannot be detected. The host must use one backend
object per physical queue and serialize any direct native access. Keep
the backend and all submitted resources alive through the terminal wait.
An application's submit ticket is meaningful only on its original backend.

```cpp
#include <nvn2maleoon/queue.hpp>

nvn2maleoon::Status submitFenced(const nvn2maleoon::api::Queue& queue,
                                const nvn2maleoon::CommandBuffer& commands,
                                const nvn2maleoon::api::Sync& fence,
                                std::uint64_t& ticket) {
    using namespace nvn2maleoon::api;
    auto rc = nvnQueueSubmitCommands(queue, commands, ticket);
    if (rc != NX_MLN_OK) return rc;
    return nvnQueueFenceSync(queue, fence);
}
```

Use a sync initialized on this device. Keep the queue even if fencing
fails after submit. The submitted work still needs `nvnQueueFinish`.
A submit snapshots the recording before invoking backend callbacks. The
caller may reset the recording after submit. A new submit cannot replace
an outstanding ticket. Only a successful submit writes the caller's ticket.

## Waiting and retry

`nvnQueueFinish(queue, timeoutNs)` waits on the queue's pending ticket.
`nvnQueueFlush(queue)` performs the same check with zero timeout. Submit
already sent the work to the backend. A flush timeout leaves the original
ticket active. Retry the wait without repeating the submission.
`nvnSyncWait(sync, timeoutNs)` waits on a particular fenced submission.
`nvnQueueWaitSync(queue, sync, timeoutNs)` requires that exact logical queue
and performs a host wait. It does not insert a GPU semaphore operation.
Zero timeout polls. The timeout is passed to the backend in nanoseconds.

| Backend wait outcome | Host response |
|---|---|
| `NX_MLN_OK` | Complete the ticket and preserve success for all its fences |
| `NX_MLN_WRITEBACK_FAILED` | Preserve terminal publication failure. A new submit is allowed |
| `NX_MLN_DEVICE_LOST` | Preserve terminal loss. This queue refuses further submits |
| Timeout, busy or any other error | Return the error, keep the ticket and retry that exact wait later |

Fence a pending ticket before finishing it. Several syncs can reference
that same ticket. Its first terminal observation is shared by all of them.
Repeated waits on a completed sync replay its result even after a new
submission or queue finalization. They cannot finish newer work. Reuse a
completed sync for a later ticket on the same logical queue. Finalize and
reinitialize the sync before changing queues, including a replacement
queue created on the original device.

`nvnQueueGetError` copies the last submission or active wait result without
consuming it. Idle `nvnQueueFinish` returns that result, initially
`NX_MLN_OK`. A failed submit that accepted no work leaves no fenceable
ticket. The next submit may retry unless the device was lost.

## Lifetime and backend contract

Calls pin their context. Concurrent or reentrant operations on an active
context fail promptly with `NX_MLN_BUSY`. Use separate handle copies on
different threads and serialize assignments to any one handle variable.
Queue and sync finalization return busy while work is pending or another
owner holds a copy. No finalizer waits, cancels a committed submission
or converts a timeout to success.

An acquired [window texture](window.md) reserves this queue. Submit checks
the recording's color serial and dimensions against the host-selected
target. The queue accepts no further submission until that target has
been returned, including after its GPU wait succeeds.

The queue registry retains an outstanding submission or lease if the caller
accidentally resets its last queue handle. Initialize again with the
original device to recover that queue and its pending ticket, or finish
through an already associated sync. A window lease must still be returned
after completion. A different device cannot take over.
Use explicit finalization in normal operation.

A custom backend must report failures by status and must supply a valid
nonzero ticket for accepted work. A failed commit must accept no work.
The command layer cancels a failed recording. An unexpected exception
after a ticket was assigned returns `NX_MLN_DRIVER_ERROR` and retains the
internal ticket for `nvnQueueFinish`. A thrown wait is retryable. A backend
that reports successful commit with ticket zero violates the contract.
The queue refuses to declare such work complete or reuse that backend.
Only an explicit device-lost observation can retire that invalid ticket.

These functions do not expose queue memory allocation, usage counters,
priority control, deferred flushing or GL interoperability. Presentation
uses the separate host callbacks in `window.hpp`.

## Standalone test

Build from the source tree with an existing build directory.

```sh
c++ -std=c++17 -Iinclude -Inative src/queue.cpp src/device.cpp src/commands.cpp \
    src/null.cpp tests/queue.cpp -o build/queue-test
build/queue-test
build/queue-test --list
```

The test exercises five builder functions, nine queue functions and
four sync functions against the library's `NullBackend` and a scripted
backend. It verifies begin, draw, barrier and commit failure, retryable
wait errors, sticky terminal failures, queue identity, multiple fences,
reentrant callbacks, handle recovery and finalization. The final command
lists the distinct successful calls after the assertions pass.
