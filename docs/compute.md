# Native compute dispatch

This small C++17 component submits one direct compute dispatch to a caller-owned Maleoon device. It creates a program, immutable storage-buffer bindings and a counter timeline. A successful submission has one ticket and two ordered passes. The compute pass runs first. Its dependent transfer graph contains a memory barrier that covers shader writes and subsequent host or device memory access.

## Integration

Compile `src/compute.cpp`, expose `include/` and provide an external include directory containing `maleoon/maleoon.h`. All 23 device functions come from the supplied `PFN_MlnGetDeviceProcAddr`. A host can use the module without linking a graphics loader at build time. Native headers, device libraries, applications and shader packages are supplied separately by the host developer.

Use one owner thread. Serialize access to the borrowed queue with its other users, and do not reenter this component from a driver callback. Keep the device, queue, procedure resolver, resources and their memory alive until `closeCompute` succeeds. Use a queue capable of compute and transfer graph submissions.

```cpp
#include <nvn2maleoon/compute.hpp>

using namespace nvn2maleoon;

// Keep session and ticket in the persistent owner. The host supplies
// validated code, two buffers and the native device configuration.
ComputeStatus submitExample(Compute*& session, std::uint64_t& ticket,
                            const ComputeConfig& config,
                            const std::uint32_t* words, std::size_t wordCount,
                            MlnResource source, std::uint64_t sourceCapacity,
                            MlnResource target, std::uint64_t targetCapacity) {
    if (session) return ComputeStatus::busy;
    StorageBinding storage[] = {
        {2, source, sourceCapacity, 0, 1024},
        {7, target, targetCapacity, 0, 1024},
    };
    auto result = openCompute(session, config, words, wordCount, storage, 2);
    if (result != ComputeStatus::ok) return result;
    result = dispatchCompute(session, {256,1,1}, ticket);
    if (result == ComputeStatus::ok)
        result = waitCompute(session, ticket, 1'000'000);
    if (!pendingCompute(session)) {
        auto closed = closeCompute(session);
        if (result == ComputeStatus::ok) return closed;
    }
    return result;
}
```

The example assumes a shader that processes one 32-bit word per workgroup. If a ticket survives the first wait, preserve the session and retry `waitCompute` for that ticket. A zero timeout polls the timeline counter. A successful native wait still requires a counter value at least as large as the ticket.

## State and lifetime

| Operation | Contract |
| --- | --- |
| `openCompute` | Pass a null output pointer. The component copies the code and the descriptions, and borrows the resources. Program creation is synchronous. A failure leaves the original pointer intact. |
| `dispatchCompute` | Supply a positive group count for each axis. A successful submission changes the output ticket. Another dispatch while it is active returns `busy` and keeps the ticket. |
| `pendingCompute` | Returns the ticket whose completion still needs confirmation, or zero. |
| `waitCompute` | Accepts only the latest ticket from this session. A timeout, early wake or transient query failure keeps the ticket and resources alive. Retry without resubmitting. The latest completed ticket can be waited again. |
| `closeCompute` | Returns `busy` while a ticket is pending. Otherwise releases the session and clears its pointer. A null pointer is accepted. |

A device loss reported by the driver is terminal. The component releases the in-flight graph and rejects further dispatches. Close the session before destroying the borrowed device. A timeout never implies device loss. The host driver must treat an unsuccessful queue submission as rejected, with no accepted work. Failure during creation releases the objects already created. A native creation function returning a null handle produces `driverError`.

## Scope

- Supply a trusted, validated SPIR-V 1.3 to 1.5 module, expressed as a host array of 32-bit words. Run a full SPIR-V validator before calling this API. The module checks a narrow interface and assumes the rest is valid. See the [Khronos SPIR-V specification](https://registry.khronos.org/SPIR-V/specs/unified1/SPIRV.html).
- Use the Shader capability, Logical addressing, GLSL450 memory model and one GLCompute entry named `main`. Specify a literal LocalSize. An optional constant WorkgroupSize must agree with it. Extensions, specialization constants, additional execution modes and grouped decorations are rejected.
- Declare between 1 and 32 distinct scalar storage-buffer descriptors in set zero. The storage class must be StorageBuffer and the pointer must point directly to a Block-decorated structure. Arrays inside that structure are allowed. Pass descriptions in increasing binding order. The slots must match the module exactly.
- Buffer offsets and lengths are in bytes, both multiples of four. Nonzero ranges must fit within the supplied logical buffer size and the device's descriptor limit. The device offset alignment also applies. Reusing a buffer in multiple slots requires disjoint byte ranges and equal capacities. The host must guarantee disjoint backing for different handles.
- The host validates usage flags, device features, local memory needs, per-axis local sizes, shader indexing and the supplied buffer capacities. It finishes external producers before submission, flushes any noncoherent host writes and invalidates noncoherent host mappings after successful completion. This component does not allocate buffers or insert synchronization for other submissions.
- The implementation caps code at 4,194,304 words and the identifier bound at 1,048,576. A session fixes its program and storage ranges for its lifetime. There is no indirect dispatch, push data, image or sampler binding, queue ownership transfer, compiler timeout or in-flight cancellation.

## Test

`tests/compute.cpp` provides a synthetic function table and constructs an independent integer example directly from SPIR-V instructions. It checks object dependencies, delayed completion, repeated waits, reuse, resource destruction, missing procedures, creation failures and device loss. It models one arithmetic operation on host arrays. The same synthetic shader was also exercised on a system Maleoon device. See [the output checks](validation.md).
