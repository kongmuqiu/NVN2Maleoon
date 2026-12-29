// SPDX-License-Identifier: MIT
#pragma once

#include <maleoon/maleoon.h>
#include <cstddef>
#include <cstdint>

namespace nvn2maleoon {

// This module borrows native handles. Serialize all calls on one owner
// thread and keep the device, queue and bound storage alive until close.
struct Compute;

enum class ComputeStatus {
    ok, busy, timeout, invalidArgument, invalidShader, unsupported,
    missingApi, outOfMemory, deviceLost, driverError
};

struct ComputeConfig {
    MlnDevice device{};
    MlnQueue queue{};
    PFN_MlnGetDeviceProcAddr getDeviceProcAddr{};
};

// One scalar storage-buffer descriptor in set 0. All sizes are bytes.
// The owner supplies the logical buffer size and guarantees the shader
// accesses only the declared range. Bindings must increase strictly.
struct StorageBinding {
    std::uint32_t binding{};
    MlnResource buffer{};
    std::uint64_t bufferBytes{};
    std::uint64_t offset{};
    std::uint64_t bytes{};
};

struct WorkgroupCount {
    std::uint32_t x{}, y{}, z{};
};

// out must be null. SPIR-V length is in 32-bit words. Pass validated,
// trusted compute code with one main entry and literal LocalSize.
ComputeStatus openCompute(Compute*& out, const ComputeConfig& config,
                          const std::uint32_t* words, std::size_t wordCount,
                          const StorageBinding* bindings, std::size_t bindingCount) noexcept;

// Only a successful submit changes ticket. One dispatch may be pending.
ComputeStatus dispatchCompute(Compute*, WorkgroupCount, std::uint64_t& ticket) noexcept;
std::uint64_t pendingCompute(const Compute*) noexcept;

// A zero timeout polls the counter. Retry timeout or a transient driver
// error with the same ticket. An already completed latest ticket stays valid.
ComputeStatus waitCompute(Compute*, std::uint64_t ticket, std::uint64_t timeoutNs) noexcept;

// Never waits or cancels live work. Busy leaves the handle intact.
ComputeStatus closeCompute(Compute*&) noexcept;

} // namespace nvn2maleoon
