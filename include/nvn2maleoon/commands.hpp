#pragma once
// Typed command interface for hosts that have already decoded NVN calls.
// Resources are owned by the submitting device. Ranges use provider keys.
#include "nx_mln_adapter.h"
#include "nx_mln_raster.h"
#include "nx_mln_targets.h"
#include "nx_mln_seed_bindings.h"
#include <cstdint>
#include <vector>
#include <memory>

namespace nvn2maleoon {
namespace api { struct DeviceContext; struct Recording; }
using Status = NxMlnStatus;
using Handle = NxMlnId;

class Backend {
public:
    virtual ~Backend() = default;
    virtual Status begin(const NxMlnTargetPass&) = 0;
    virtual Status barrier() = 0;
    virtual Status draw(const NxMlnDraw&, const NxMlnRasterState&, const NxMlnSeedBatch&) = 0;
    virtual Status commit(uint64_t& ticket) = 0;
    virtual void cancel() noexcept = 0;
    virtual Status wait(uint64_t ticket, uint64_t timeoutNs) = 0;
};

// A recording is a single named render pass. Uniform bytes are copied at
// draw time. Resource handles must stay valid through the final GPU signal.
class CommandBuffer {
public:
    Status beginRecording(const NxMlnTargetPass& target);
    Status bindProgram(Handle program);
    Status bindVertexBuffer(Handle vertex, uint64_t offset = 0);
    Status bindIndexBuffer(Handle indices, uint64_t offset = 0);
    Status setRasterState(const NxMlnRasterState& state);
    Status barrier();
    Status drawArrays(uint32_t first, uint32_t count, uint32_t instances = 1,
                      uint32_t firstInstance = 0, const NxMlnSeedBatch& uniforms = {});
    Status drawElements(uint32_t first, uint32_t count, int32_t baseVertex = 0,
                        uint32_t instances = 1, uint32_t firstInstance = 0,
                        const NxMlnSeedBatch& uniforms = {});
    Status endRecording();
    void reset() noexcept;
    Status submit(Backend& backend, uint64_t& ticket) const;
    // Lists recorded through the source API keep their originating device.
    // A low-level list can be used with any compatible resource owner.
    bool accepts(const std::shared_ptr<const api::DeviceContext>& device) const noexcept {
        return !origin_ || origin_ == device;
    }
    const NxMlnTargetPass& targetPass() const noexcept { return target_; }
    size_t drawCount() const noexcept { return packets_.size(); }

private:
    enum class State { Idle, Recording, Ready, Invalid };
    struct Packet {
        NxMlnDraw command{};
        NxMlnRasterState raster{};
        bool barrierBefore = false;
        std::vector<NxMlnSeedSlot> slots;
        std::vector<NxMlnSeedValue> metadata;
        std::vector<std::vector<uint8_t>> bytes;
    };
    Status reject(Status);
    Status append(bool indexed, uint32_t first, uint32_t count, int32_t base,
                  uint32_t instances, uint32_t firstInstance, const NxMlnSeedBatch& uniforms);
    friend struct api::Recording;
    std::shared_ptr<const api::DeviceContext> origin_;
    State state_ = State::Idle;
    NxMlnTargetPass target_{};
    NxMlnDraw current_{};
    NxMlnRasterState raster_{};
    bool pendingBarrier_ = false;
    std::vector<Packet> packets_;
};

// No API loader, graphics context or shaders required. For command testing.
class NullBackend final : public Backend {
public:
    struct Counts { uint64_t draws{}, indexed{}, barriers{}, uniformBytes{}; };
    Status begin(const NxMlnTargetPass&) override;
    Status barrier() override;
    Status draw(const NxMlnDraw&, const NxMlnRasterState&, const NxMlnSeedBatch&) override;
    Status commit(uint64_t&) override;
    void cancel() noexcept override;
    Status wait(uint64_t, uint64_t) override;
    const Counts& lastSubmission() const noexcept { return published_; }
private:
    Counts pending_{}, published_{};
    uint64_t completed_{};
    bool open_{};
};

// Borrows the renderer, which itself borrows the native device and queue.
class MaleoonBackend final : public Backend {
public:
    explicit MaleoonBackend(NxMlnRenderer* renderer) : renderer_(renderer) {}
    Status begin(const NxMlnTargetPass&) override;
    Status barrier() override;
    Status draw(const NxMlnDraw&, const NxMlnRasterState&, const NxMlnSeedBatch&) override;
    Status commit(uint64_t&) override;
    void cancel() noexcept override;
    Status wait(uint64_t, uint64_t) override;
private:
    NxMlnRenderer* renderer_;
};
} // namespace nvn2maleoon
