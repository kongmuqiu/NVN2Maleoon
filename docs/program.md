# Source-level graphics programs

`<nvn2maleoon/program.hpp>` manages host-created graphics program IDs. The command library builds `src/program.cpp` without any native graphics functions. The optional native library also builds `src/program_native.cpp` and supplies an operation table that calls `nx_mln_program` and `nx_mln_release`.

## Native setup

Create the renderer and a device whose backend uses that same renderer. The host is responsible for matching the pair and for choosing a compatible vertex layout and shader interface. The program store keeps the front-end device alive and borrows the operation context. The native context is the renderer.

```cpp
#include <nvn2maleoon/program.hpp>

using namespace nvn2maleoon::api;
using nvn2maleoon::Status;

Status registerPair(const Device& device, NxMlnRenderer* renderer,
                    const NxMlnProgramDesc& code, ProgramHost& host, Program& program) {
    ProgramBuilder builder;
    ProgramOperations ops;
    auto rc = nvnProgramBuilderSetDevice(builder, device);
    if (rc == NX_MLN_OK) rc = nvnProgramBuilderSetShaders(builder, code);
    if (rc == NX_MLN_OK) rc = nativeProgramOperations(renderer, ops);
    if (rc == NX_MLN_OK) rc = openProgramHost(host, device, ops);
    if (rc == NX_MLN_OK) rc = nvnProgramInitializeFromBuilder(program, builder, host);
    return rc;
}
```

Use empty `host` and `program` handles for this example. If opening the host succeeds, retain it through cleanup even if registration fails. A store can manage many programs for the same device. To create an empty program first, call `nvnProgramInitialize(program, host)`, then `nvnProgramSetShaders(program, code)`. An empty program cannot be bound.

## Shader contract

Supply a trusted, independently validated SPIR-V vertex and fragment pair in `NxMlnProgramDesc`. Sizes are bytes and both pointers must address aligned arrays of 32-bit words. The builder copies both stages in one operation. A failed update preserves the previous pair. `nvnProgramBuilderGetShaderCount` returns zero or two. `nvnProgramBuilderGetShaders` borrows the current source until it is replaced, reset or destroyed. A copied builder shares immutable source. Device references in builders are weak.

The interface checks lengths, the SPIR-V header, instruction boundaries, stage selection and the structure of the entry function. The accepted profile has a maximum of 16 MiB per stage, SPIR-V 1.0 through 1.5, Shader capability only, Logical addressing and the GLSL450 memory model. Each module has one entry named `main` with a void return type and no parameters. The fragment stage requires OriginUpperLeft. Additional execution modes and extensions are unsupported. Full semantic validation, cross-stage matching and descriptor layout validation remain host responsibilities.

The module accepts no source-language strings, device-specific executable blobs, ray tracing programs, subroutine linkage or hardware resource queries. The debug label belongs to the front-end program and can be inspected through `inspectProgram`. Its returned string view is borrowed.

## Recording and submission

```cpp
#include <nvn2maleoon/program.hpp>
using namespace nvn2maleoon;
using namespace nvn2maleoon::api;

Status bindForRecording(const Program& program, const Device& device,
                        nvn2maleoon::CommandBuffer& commands, ProgramBinding& pin) {
    auto rc = retainProgram(program, device, pin);
    if (rc == NX_MLN_OK) {
        rc = commands.bindProgram(pin.handle());
        if (rc != NX_MLN_OK) pin = {};
    }
    return rc;
}
```

The command buffer stores a numeric ID. The host stores each `ProgramBinding` alongside the recording. Retain it through every possible replay and every outstanding submission using that ID. After submission the host may move the pin into its in-flight record. A timeout leaves the same ticket live. Never drop the pin on a timeout or resubmit merely to poll. Once the recording is discarded and the final submission no longer uses the ID, assign `pin = {}`. For the source recorder, pass `pin.handle()` to `nvnCommandBufferBindProgram` with the same ownership rules.

A binding or another program reference makes replacement and finalization return `NX_MLN_BUSY`. A binding must be empty when passed to `retainProgram`. The device must match the store. The host serializes all operations for the renderer and its store.

## Replacement and cleanup

1. A replacement first builds a fresh candidate while the old program stays active. The host's create callback consumes the code synchronously and supplies a unique, nonzero ID on success. Each distinct ID is an independent resource.
2. Only a successful release transfers ownership away from this module. If releasing the old ID fails, the original stays active. The module tries to retire the unused candidate. An unsuccessful rollback retains both IDs. `inspectProgram` reports `cleanupPending`. A later retry cleans up the candidate before creating another one.
3. Call `nvnProgramFinalize` on the last reference. A failed release preserves the handle and its state. Retry after the underlying condition clears. `collectPrograms` also reclaims unused candidates and resources whose program references have all been dropped. A live binding still owns its program.
4. Call `closeProgramHost` before closing the renderer or destroying the operation context. The store remains valid on a busy or failed close. No callback is invoked from a destructor. Keep an explicit host reference until close succeeds. If a device is permanently lost, the owner must follow its renderer teardown procedure, discard outstanding recordings and prevent further callbacks into a destroyed renderer. A device loss does not imply successful per-resource release.

Custom callbacks use the same nonthrowing signatures. A failed create should leave the output at zero. If the callback transfers a fresh ID despite reporting an error, the store retains responsibility for its cleanup. A failure before a program reaches the caller can therefore leave cleanup work on the store. Callbacks must not reenter the store or mutate the caller's handles.

## Host verification

`tests/program.cpp` uses the repository's synthetic vertex and fragment modules with a host-owned resource table. It passes a retained ID through a real command buffer, models an outstanding ticket, forces release and rollback failures, checks resumption and verifies exactly one successful retirement per created ID. The `--list` option runs all assertions before printing the names of successful program API calls. These host tests do not execute GPU shaders.
