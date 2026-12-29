# Host sampler descriptors

`<nvn2maleoon/sampler.hpp>` provides 25 builder functions and 15 sampler
functions under `nvn2maleoon::api`. Link `src/sampler.cpp` with the host
device library. The descriptor reuses `CompareFunc` from `state.hpp`.
These are C++17 source types with host-defined values and defaults.

**Scope.** Initializing a sampler saves an immutable description. It creates
no GPU object and makes no device capability query. A host integrating
image bindings must supply a compatible native sampler and manage its
lifetime through submission. Neither a descriptor address nor its debug
ID is a native handle. No sampler pool is provided by this module.

## Creating a snapshot

```cpp
#include <nvn2maleoon/sampler.hpp>

nvn2maleoon::Status makeLinearSampler(const nvn2maleoon::api::Device& device,
                                     nvn2maleoon::api::Sampler& out) {
    using namespace nvn2maleoon::api;
    SamplerBuilder builder{};
    auto rc = nvnSamplerBuilderSetDevice(builder, device);
    if (rc != NX_MLN_OK) return rc;
    rc = nvnSamplerBuilderSetMinMagFilter(builder, SamplerMinFilter::linearMipmapLinear,
                                          SamplerMagFilter::linear);
    if (rc != NX_MLN_OK) return rc;
    rc = nvnSamplerBuilderSetLodClamp(builder, 0.0f, 7.0f);
    if (rc != NX_MLN_OK) return rc;
    return nvnSamplerInitialize(out, builder);
}
```

Start with an empty `Sampler`. A builder holds its device weakly.
`nvnSamplerBuilderSetDefaults` resets both device and configuration.
`nvnSamplerInitialize` requires a live device, revalidates every field
and copies the descriptor. Subsequent builder edits cannot change a
sampler. Each live sampler retains its device. Keep the backend alive for
the full lifetime of that device. A successful builder device query also
returns an owning reference.

## Values and comparisons

| Descriptor field | Host default | Accepted values |
|---|---|---|
| Minification, magnification | Nearest, nearest | Six minification filters, nearest or linear magnification |
| S, T, R address modes | Repeat | Repeat, mirrored repeat, edge clamp, border clamp, mirror edge clamp |
| LOD interval | [0, 1000] | Finite endpoints with minimum ≤ maximum |
| LOD bias, snap | 0, 0 | Finite bias, finite nonnegative snap |
| Compare mode and function | Disabled, less or equal | Disabled or reference comparison and one of eight comparisons |
| Border color | Four floating-point zeros | Four finite floats, four signed 32-bit integers or four unsigned 32-bit integers |
| Maximum anisotropy | 1 | Finite and at least 1 |
| Reduction filter | Weighted average | Weighted average, minimum, maximum |

The active border color carries its type. Use the matching `GetBorderColor`,
`GetBorderColori` or `GetBorderColorui` function. A type mismatch returns
`NX_MLN_BAD_STATE` and leaves the output unchanged. No normalization or
reinterpretation is performed. Read the saved LOD snap directly from
`sampler->descriptor.lodSnap` on a live handle.

`nvnSamplerCompare` requires the same device and equal values for every
descriptor field, even options disabled by another switch. Float comparisons
use exact numeric equality. A color with a different component type compares
unequal. Labels and debug IDs do not affect equality. IDs are nonzero and
unique among samplers initialized through this module. Labels are copied.
Serialize label updates and handle ownership changes on the host.

Invalid parameter values return `NX_MLN_BAD_ARGUMENT`. Missing or expired
devices, null sampler queries and initializing an occupied handle return
`NX_MLN_BAD_STATE`. Failed operations preserve output arguments.
`nvnSamplerFinalize` returns `NX_MLN_BUSY` while another owner holds a copy,
and `nvnDeviceFinalize` does the same while a sampler retains that device.
Release additional references and retry. A successful finalization clears
the handle.

## Host verification

Build from the source tree with an existing build directory.

```sh
c++ -std=c++17 -Iinclude -Inative src/sampler.cpp src/device.cpp src/null.cpp \
    tests/sampler.cpp -o build/sampler-test
build/sampler-test
build/sampler-test --list
```

The test uses `NullBackend`. It checks each descriptor field independently
for equality, exercises all three border types, forces expired and busy
handles, and verifies that invalid or directly edited descriptors cannot
be initialized. Runtime checks stay active in release builds. The last
command lists the distinct successful sampler calls after all checks pass.
