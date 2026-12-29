// SPDX-License-Identifier: MIT
#pragma once
#include <nvn2maleoon/device.hpp>

namespace nvn2maleoon::api {

// The host serializes all operations on a store, including access through
// programs, bindings and callbacks. The context outlives closeProgramHost.
struct ProgramOperations {
    void* user{};
    // Consume the code synchronously. Success supplies a fresh nonzero ID.
    Status (*create)(void* user, const NxMlnProgramDesc&, Handle& out) noexcept {};
    // Only success retires the ID. Any other status keeps it caller-owned.
    Status (*release)(void* user, Handle id) noexcept {};
};

struct ProgramHostState;
struct ProgramState;
struct ProgramSource;
using ProgramHost = std::shared_ptr<ProgramHostState>;
using Program = std::shared_ptr<const ProgramState>;

struct ProgramBuilder {
    std::weak_ptr<const DeviceContext> device;
    std::shared_ptr<const ProgramSource> source;
};

Status openProgramHost(ProgramHost&, const Device&, ProgramOperations);
Status collectPrograms(const ProgramHost&);
Status closeProgramHost(ProgramHost&);

// Defined by the optional native target only. Use the renderer that owns
// the device's backend. The returned table borrows the renderer.
Status nativeProgramOperations(NxMlnRenderer*, ProgramOperations& out) noexcept;

Status nvnProgramBuilderSetDefaults(ProgramBuilder&);
Status nvnProgramBuilderSetDevice(ProgramBuilder&, const Device&);
Status nvnProgramBuilderGetDevice(const ProgramBuilder&, Device& out);
Status nvnProgramBuilderSetShaders(ProgramBuilder&, const NxMlnProgramDesc&);
Status nvnProgramBuilderGetShaderCount(const ProgramBuilder&, uint32_t& out);
// Borrows both stages from the builder's current immutable source.
Status nvnProgramBuilderGetShaders(const ProgramBuilder&, NxMlnProgramDesc& out);

Status nvnProgramInitialize(Program&, const ProgramHost&);
Status nvnProgramInitializeFromBuilder(Program&, const ProgramBuilder&, const ProgramHost&);
Status nvnProgramSetShaders(const Program&, const NxMlnProgramDesc&);
Status nvnProgramSetDebugLabel(const Program&, std::string_view);
Status nvnProgramFinalize(Program&);

struct ProgramSummary {
    bool ready{};
    bool cleanupPending{};
    std::string_view label; // borrowed until the label changes or the owner closes
};
Status inspectProgram(const Program&, ProgramSummary& out);

// Retain one binding alongside every command buffer that uses the ID.
// Release after discarding the recording and joining its last submission.
class ProgramBinding {
    Program owner_;
    friend Status retainProgram(const Program&, const Device&, ProgramBinding&);
public:
    Handle handle() const noexcept;
};
Status retainProgram(const Program&, const Device&, ProgramBinding& out);

} // namespace nvn2maleoon::api
