#include <nvn2maleoon/commands.hpp>
#include "binding_validation.hpp"
#include <nvn2maleoon/device.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>
#include <utility>

namespace nvn2maleoon {
Status CommandBuffer::reject(Status status) {
    state_ = State::Invalid;
    return status;
}
void CommandBuffer::reset() noexcept {
    origin_.reset();
    state_ = State::Idle;
    current_ = {};
    raster_ = {};
    target_ = {};
    pendingBarrier_ = false;
    packets_.clear();
}
Status CommandBuffer::beginRecording(const NxMlnTargetPass& target) {
    if (state_ != State::Idle) return NX_MLN_BAD_STATE;
    const uint32_t allowed = NX_MLN_TARGET_CLEAR | NX_MLN_TARGET_CLEAR_DEPTH | NX_MLN_TARGET_BARRIER;
    if (target.flags & ~allowed) return reject(NX_MLN_UNSUPPORTED);
    if (!target.color || target.color == target.depth || !target.width || !target.height ||
        (!target.depth && (target.flags & NX_MLN_TARGET_CLEAR_DEPTH)))
        return reject(NX_MLN_BAD_ARGUMENT);
    if (target.depth && (!std::isfinite(target.clearDepth) || target.clearDepth < 0 || target.clearDepth > 1))
        return reject(NX_MLN_BAD_ARGUMENT);
    for (float value : target.clear) if (!std::isfinite(value)) return reject(NX_MLN_BAD_ARGUMENT);
    target_ = target;
    state_ = State::Recording;
    return NX_MLN_OK;
}
Status CommandBuffer::bindProgram(Handle program) {
    if (state_ != State::Recording) return NX_MLN_BAD_STATE;
    current_.program = program;
    return NX_MLN_OK;
}
Status CommandBuffer::bindVertexBuffer(Handle vertex, uint64_t offset) {
    if (state_ != State::Recording) return NX_MLN_BAD_STATE;
    if (!vertex && offset) return reject(NX_MLN_BAD_ARGUMENT);
    current_.vertexBuffer = vertex;
    current_.vertexOffset = offset;
    return NX_MLN_OK;
}
Status CommandBuffer::bindIndexBuffer(Handle indices, uint64_t offset) {
    if (state_ != State::Recording) return NX_MLN_BAD_STATE;
    if (!indices && offset) return reject(NX_MLN_BAD_ARGUMENT);
    current_.indexBuffer = indices;
    current_.indexOffset = offset;
    return NX_MLN_OK;
}
Status CommandBuffer::setRasterState(const NxMlnRasterState& state) {
    if (state_ != State::Recording) return NX_MLN_BAD_STATE;
    if (state.topology > NX_MLN_TRIANGLE_FAN) return reject(NX_MLN_UNSUPPORTED);
    raster_ = state;
    return NX_MLN_OK;
}
Status CommandBuffer::barrier() {
    if (state_ != State::Recording) return NX_MLN_BAD_STATE;
    if (packets_.empty()) target_.flags |= NX_MLN_TARGET_BARRIER;
    else pendingBarrier_ = true;
    return NX_MLN_OK;
}
Status CommandBuffer::drawArrays(uint32_t first, uint32_t count, uint32_t instances,
                                 uint32_t firstInstance, const NxMlnSeedBatch& uniforms) {
    return append(false, first, count, 0, instances, firstInstance, uniforms);
}
Status CommandBuffer::drawElements(uint32_t first, uint32_t count, int32_t baseVertex,
                                   uint32_t instances, uint32_t firstInstance,
                                   const NxMlnSeedBatch& uniforms) {
    return append(true, first, count, baseVertex, instances, firstInstance, uniforms);
}
Status CommandBuffer::append(bool indexed, uint32_t first, uint32_t count, int32_t base,
                             uint32_t instances, uint32_t firstInstance, const NxMlnSeedBatch& batch) {
    if (state_ != State::Recording) return NX_MLN_BAD_STATE;
    if (!current_.program || !current_.vertexBuffer || (indexed && !current_.indexBuffer))
        return reject(NX_MLN_BAD_STATE);
    if (!nx_mln_valid_count(raster_.topology, count) || !instances ||
        first > UINT32_MAX - (count - 1) || firstInstance > UINT32_MAX - (instances - 1))
        return reject(NX_MLN_BAD_ARGUMENT);
    if (batch.slotCount != batch.valueCount || (batch.slotCount && (!batch.slots || !batch.values)))
        return reject(NX_MLN_BAD_ARGUMENT);
    Packet packet;
    packet.command = current_;
    packet.command.first = first;
    packet.command.count = count;
    packet.command.instanceCount = instances;
    packet.command.firstInstance = firstInstance;
    packet.command.baseVertex = base;
    if (!indexed) {
        packet.command.indexBuffer = 0;
        packet.command.indexOffset = 0;
    }
    packet.raster = raster_;
    packet.barrierBefore = pendingBarrier_;
    try {
        for (size_t i = 0; i < batch.slotCount; ++i) {
            const auto& slot = batch.slots[i];
            const auto& value = batch.values[i];
            const auto valid = detail::validateBinding(slot,value);
            if (valid != NX_MLN_OK) return reject(valid);
            if (i && (slot.set < batch.slots[i-1].set ||
                (slot.set == batch.slots[i-1].set && slot.binding <= batch.slots[i-1].binding)))
                return reject(NX_MLN_BAD_ARGUMENT);
            packet.slots.push_back(slot);
            if (slot.type == NX_SEED_UNIFORM) {
                const auto* p = static_cast<const uint8_t*>(value.bytes);
                packet.bytes.emplace_back(p,p+value.byteCount);
                packet.metadata.emplace_back();
            } else {
                packet.bytes.emplace_back();
                packet.metadata.push_back(value);
            }
        }
        packets_.push_back(std::move(packet));
    } catch (const std::bad_alloc&) { return reject(NX_MLN_NO_MEMORY); }
    pendingBarrier_ = false;
    return NX_MLN_OK;
}
Status CommandBuffer::endRecording() {
    if (state_ != State::Recording) return NX_MLN_BAD_STATE;
    if (packets_.empty() || pendingBarrier_) return reject(NX_MLN_BAD_STATE);
    state_ = State::Ready;
    return NX_MLN_OK;
}
Status CommandBuffer::submit(Backend& backend, uint64_t& ticket) const {
    ticket = 0;
    if (state_ != State::Ready) return NX_MLN_BAD_STATE;
    if (origin_ && &origin_->backend != &backend) return NX_MLN_BAD_ARGUMENT;
    std::vector<NxMlnSeedValue> values;
    try {
        size_t maxCount = 0;
        for (const auto& packet : packets_) maxCount = std::max(maxCount, packet.slots.size());
        values.reserve(maxCount);
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    Status rc = backend.begin(target_);
    if (rc != NX_MLN_OK) return rc;
    for (const auto& packet : packets_) {
        if (packet.barrierBefore && (rc = backend.barrier()) != NX_MLN_OK) break;
        values.clear();
        for (size_t i = 0; i < packet.slots.size(); ++i) {
            const auto& slot = packet.slots[i];
            auto v = packet.metadata[i];
            if (slot.type == NX_SEED_UNIFORM) {
                v.set = slot.set;
                v.binding = slot.binding;
                v.type = slot.type;
                v.stageMask = slot.stageMask;
                v.bytes = packet.bytes[i].data();
                v.byteCount = packet.bytes[i].size();
                v.texture = v.sampler = UINT32_MAX;
            }
            values.push_back(v);
        }
        const NxMlnSeedBatch batch{packet.slots.data(),packet.slots.size(),values.data(),values.size()};
        rc = backend.draw(packet.command, packet.raster, batch);
        if (rc != NX_MLN_OK) break;
    }
    if (rc == NX_MLN_OK) rc = backend.commit(ticket);
    if (rc != NX_MLN_OK) {
        backend.cancel();
        ticket = 0;
    }
    return rc;
}
} // namespace nvn2maleoon
