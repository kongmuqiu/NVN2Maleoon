#include <nvn2maleoon/recording.hpp>
#include "binding_validation.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace nvn2maleoon::api {
namespace {
struct Binding {
    NxMlnSeedSlot slot{};
    std::vector<uint8_t> bytes;
    NxMlnSeedValue reference{};
};
using Bindings = std::vector<Binding>;
bool finite(const Color& color) {
    for (float f : color) if (!std::isfinite(f)) return false;
    return true;
}
bool depthValue(float z) { return z >= 0 && z <= 1; }
using Key = std::pair<uint32_t,uint32_t>;
auto position(Bindings& data, Key key) {
    return std::lower_bound(data.begin(),data.end(),key,[](const Binding& u, Key k){
        return Key{u.slot.set,u.slot.binding} < k;
    });
}
Status store(Bindings& data, const NxMlnSeedSlot& slot, const void* bytes, size_t size, bool replace) {
    if (slot.type != NX_SEED_UNIFORM || slot.count != 1 || slot.write ||
        slot.set > 1 || !slot.stageMask || (slot.stageMask & ~3u)) return NX_MLN_UNSUPPORTED;
    if (slot.binding == UINT32_MAX) return NX_MLN_UNSUPPORTED;
    if (!bytes || !size || size < slot.minBytes || size > 65536) return NX_MLN_BAD_ARGUMENT;
    const auto it = position(data,{slot.set,slot.binding});
    const bool found = it != data.end() && it->slot.set == slot.set && it->slot.binding == slot.binding;
    if (found && !replace) return NX_MLN_BAD_ARGUMENT;
    if (!found && data.size() >= 64) return NX_MLN_UNSUPPORTED;
    const auto* first = static_cast<const uint8_t*>(bytes);
    try {
        Binding update{slot,std::vector<uint8_t>(first,first+size)};
        if (found) *it = std::move(update);
        else data.insert(it,std::move(update));
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    return NX_MLN_OK;
}
} // namespace

struct Recording {
    Device device;
    std::string label;
    explicit Recording(Device d) : device(std::move(d)) {}
    struct Pass {
        bool recording{}, failed{}, started{}, bound{}, initialBarrier{}, hasDepthState{};
        Handle program{}, vertex{};
        uint64_t vertexOffset{};
        NxMlnTargetPass target{};
        NxMlnRasterState dynamic{};
        RasterBindings states{};
        Bindings bindings;
        CommandBuffer commands;
    } pass;
    void emit(CommandBuffer& out) {
        pass.commands.origin_ = device;
        out = std::move(pass.commands);
        pass = {};
    }
};

namespace {
bool active(const Recorder& r) { return r && r->pass.recording && !r->pass.failed; }
Status draw(const Recorder& r, NxMlnTopology topology, Indices range, int32_t base,
            uint32_t instances, uint32_t firstInstance, bool indexed) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    auto& p = r->pass;
    if (!p.bound || !p.program || !p.vertex) return NX_MLN_BAD_STATE;
    if ((indexed && !range.resource) || !nx_mln_valid_count(topology,range.count) ||
        !instances || range.first > UINT32_MAX-(range.count-1) ||
        firstInstance > UINT32_MAX-(instances-1)) return NX_MLN_BAD_ARGUMENT;
    auto raster = p.dynamic;
    raster.topology = topology;
    auto rc = p.states.apply(raster);
    if (rc != NX_MLN_OK) return rc;
    if (!p.hasDepthState) raster.attachments.depth = NX_DEPTH_INHERIT;
    if (!p.target.depth && p.states.depthStencil.depthTest) return NX_MLN_BAD_STATE;
    if (!p.started) {
        auto pass = p.target;
        if (p.initialBarrier) pass.flags |= NX_MLN_TARGET_BARRIER;
        rc = p.commands.beginRecording(pass);
        if (rc != NX_MLN_OK) { p.failed = true; return rc; }
        p.started = true;
    }
    std::array<NxMlnSeedSlot,64> slots{};
    std::array<NxMlnSeedValue,64> values{};
    for (size_t i = 0; i < p.bindings.size(); ++i) {
        const auto& u = p.bindings[i];
        slots[i] = u.slot;
        auto& v = values[i];
        if (u.slot.type != NX_SEED_UNIFORM) { v = u.reference; continue; }
        v.set = u.slot.set;
        v.binding = u.slot.binding;
        v.stageMask = u.slot.stageMask;
        v.type = NX_SEED_UNIFORM;
        v.texture = v.sampler = UINT32_MAX;
        v.bytes = u.bytes.data();
        v.byteCount = u.bytes.size();
    }
    const NxMlnSeedBatch batch{slots.data(),p.bindings.size(),values.data(),p.bindings.size()};
    rc = p.commands.setRasterState(raster);
    if (rc == NX_MLN_OK) rc = p.commands.bindProgram(p.program);
    if (rc == NX_MLN_OK) rc = p.commands.bindVertexBuffer(p.vertex,p.vertexOffset);
    if (rc == NX_MLN_OK && indexed) rc = p.commands.bindIndexBuffer(range.resource,range.byteOffset);
    if (rc == NX_MLN_OK) {
        rc = indexed ? p.commands.drawElements(range.first,range.count,base,instances,firstInstance,batch)
                     : p.commands.drawArrays(range.first,range.count,instances,firstInstance,batch);
    }
    if (rc != NX_MLN_OK) p.failed = true;
    return rc;
}
} // namespace

Status nvnCommandBufferInitialize(Recorder& r, const Device& device) {
    if (!device) return NX_MLN_BAD_ARGUMENT;
    return detail::create(r,device);
}
Status nvnCommandBufferFinalize(Recorder& r) {
    if (r && r->pass.recording) return NX_MLN_BUSY;
    return detail::release(r);
}
Status nvnCommandBufferSetDebugLabel(const Recorder& r, std::string_view label) {
    return detail::label(r,label);
}
Status nvnCommandBufferBeginRecording(const Recorder& r) {
    if (!r || r->pass.recording) return NX_MLN_BAD_STATE;
    r->pass = {};
    r->pass.recording = true;
    return NX_MLN_OK;
}
Status nvnCommandBufferIsRecording(const Recorder& r, bool& out) {
    if (!r) return NX_MLN_BAD_STATE;
    out = r->pass.recording;
    return NX_MLN_OK;
}
Status nvnCommandBufferSetRenderTargets(const Recorder& r, const NxMlnTargetPass& target) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (r->pass.started) return NX_MLN_UNSUPPORTED;
    CommandBuffer validation;
    const auto rc = validation.beginRecording(target);
    if (rc != NX_MLN_OK) return rc;
    r->pass.target = target;
    r->pass.bound = true;
    return NX_MLN_OK;
}
Status nvnCommandBufferClearColor(const Recorder& r, const Color& value) {
    if (!active(r) || !r->pass.bound) return NX_MLN_BAD_STATE;
    if (r->pass.started) return NX_MLN_UNSUPPORTED;
    if (!finite(value)) return NX_MLN_BAD_ARGUMENT;
    auto& t = r->pass.target;
    std::copy(value.begin(),value.end(),t.clear);
    t.flags |= NX_MLN_TARGET_CLEAR;
    return NX_MLN_OK;
}
Status nvnCommandBufferClearDepthStencil(const Recorder& r, float depth, uint32_t stencilMask) {
    if (!active(r) || !r->pass.target.depth) return NX_MLN_BAD_STATE;
    if (r->pass.started || stencilMask) return NX_MLN_UNSUPPORTED;
    if (!depthValue(depth)) return NX_MLN_BAD_ARGUMENT;
    auto& t = r->pass.target;
    t.clearDepth = depth;
    t.flags |= NX_MLN_TARGET_CLEAR_DEPTH;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindProgram(const Recorder& r, Handle handle) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.program = handle;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindVertexBuffer(const Recorder& r, Handle handle, uint64_t offset) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (!handle && offset) return NX_MLN_BAD_ARGUMENT;
    r->pass.vertex = handle;
    r->pass.vertexOffset = offset;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindBlendState(const Recorder& r, const BlendState& state) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.states.blend = state;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindColorState(const Recorder& r, const ColorState& state) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.states.color = state;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindChannelMaskState(const Recorder& r, const ChannelMaskState& state) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.states.channelMask = state;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindPolygonState(const Recorder& r, const PolygonState& state) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.states.polygon = state;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindDepthStencilState(const Recorder& r, const DepthStencilState& state) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.states.depthStencil = state;
    r->pass.hasDepthState = true;
    return NX_MLN_OK;
}
Status nvnCommandBufferBindMultisampleState(const Recorder& r, const MultisampleState& state) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.states.multisample = state;
    return NX_MLN_OK;
}
Status nvnCommandBufferSetBlendColor(const Recorder& r, const Color& color) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (!finite(color)) return NX_MLN_BAD_ARGUMENT;
    std::copy(color.begin(),color.end(),r->pass.dynamic.blend);
    return NX_MLN_OK;
}
Status nvnCommandBufferSetDepthClamp(const Recorder& r, bool value) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    r->pass.dynamic.depthClamp = value;
    return NX_MLN_OK;
}
Status nvnCommandBufferSetDepthRange(const Recorder& r, float z0, float z1) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (!depthValue(z0) || !depthValue(z1)) return NX_MLN_BAD_ARGUMENT;
    auto& area = r->pass.dynamic.area;
    area.flags |= NX_MLN_DEPTH_RANGE;
    area.depth[0] = z0;
    area.depth[1] = z1;
    return NX_MLN_OK;
}
Status nvnCommandBufferSetPolygonOffsetClamp(const Recorder& r, float factor, float units, float clamp) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (!std::isfinite(factor) || !std::isfinite(units) || !std::isfinite(clamp)) return NX_MLN_BAD_ARGUMENT;
    auto& raster = r->pass.dynamic;
    raster.factor = factor;
    raster.units = units;
    raster.clamp = clamp;
    return NX_MLN_OK;
}
Status nvnCommandBufferSetViewport(const Recorder& r, float x, float y, float w, float h) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (!(w > 0) || !(h > 0) || !std::isfinite(x+w) || !std::isfinite(y+h)) return NX_MLN_BAD_ARGUMENT;
    auto& area = r->pass.dynamic.area;
    area.flags |= NX_MLN_VIEWPORT;
    area.viewport[0] = x;
    area.viewport[1] = y;
    area.viewport[2] = w;
    area.viewport[3] = h;
    return NX_MLN_OK;
}
Status nvnCommandBufferSetScissor(const Recorder& r, int32_t x, int32_t y, int32_t w, int32_t h) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (w < 0 || h < 0) return NX_MLN_BAD_ARGUMENT;
    auto& area = r->pass.dynamic.area;
    area.flags |= NX_MLN_SCISSOR;
    area.scissor[0] = x;
    area.scissor[1] = y;
    area.scissor[2] = w;
    area.scissor[3] = h;
    return NX_MLN_OK;
}
namespace {
constexpr ResourceKey unused{UINT32_MAX,0};
Status bindResource(const Recorder& r, const NxMlnSeedSlot& slot, uint32_t type,
                    ResourceKey texture, ResourceKey sampler, StorageRange storage) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (type != slot.type) return NX_MLN_BAD_ARGUMENT;
    NxMlnSeedValue v{};
    v.set = slot.set;
    v.binding = slot.binding;
    v.type = type;
    v.stageMask = slot.stageMask;
    v.texture = texture.index;
    v.textureGeneration = texture.generation;
    v.sampler = sampler.index;
    v.samplerGeneration = sampler.generation;
    v.address = storage.address;
    v.range = storage.size;
    v.storageAlignment = storage.alignment;
    const auto rc = nvn2maleoon::detail::validateBinding(slot,v);
    if (rc != NX_MLN_OK) return rc;
    auto& table = r->pass.bindings;
    const auto it = position(table,{slot.set,slot.binding});
    if (it != table.end() && it->slot.set == slot.set && it->slot.binding == slot.binding) {
        *it = Binding{slot,{},v};
        return NX_MLN_OK;
    }
    if (table.size() >= 64) return NX_MLN_UNSUPPORTED;
    try { table.insert(it,Binding{slot,{},v}); }
    catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    return NX_MLN_OK;
}
} // namespace
Status nvnCommandBufferBindTexture(const Recorder& r, const NxMlnSeedSlot& slot,
                                    ResourceKey texture, ResourceKey sampler) {
    return bindResource(r,slot,NX_SEED_COMBINED,texture,sampler,{});
}
Status nvnCommandBufferBindSeparateTexture(const Recorder& r, const NxMlnSeedSlot& slot, ResourceKey key) {
    return bindResource(r,slot,NX_SEED_TEXTURE,key,unused,{});
}
Status nvnCommandBufferBindSeparateSampler(const Recorder& r, const NxMlnSeedSlot& slot, ResourceKey key) {
    return bindResource(r,slot,NX_SEED_SAMPLER,unused,key,{});
}
Status nvnCommandBufferBindImage(const Recorder& r, const NxMlnSeedSlot& slot, ResourceKey key) {
    return bindResource(r,slot,NX_SEED_IMAGE,key,unused,{});
}
Status nvnCommandBufferBindStorageBuffer(const Recorder& r, const NxMlnSeedSlot& slot, StorageRange span) {
    return bindResource(r,slot,NX_SEED_STORAGE,unused,unused,span);
}
Status nvnCommandBufferBindUniformBuffer(const Recorder& r, const NxMlnSeedSlot& slot,
                                         const void* bytes, size_t count) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    return store(r->pass.bindings,slot,bytes,count,true);
}
Status nvnCommandBufferBindUniformBuffers(const Recorder& r, const NxMlnSeedBatch& batch) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (batch.slotCount != batch.valueCount || (batch.slotCount && (!batch.slots || !batch.values)))
        return NX_MLN_BAD_ARGUMENT;
    if (batch.slotCount > 64) return NX_MLN_UNSUPPORTED;
    Bindings replacement;
    try {
        for (const auto& item : r->pass.bindings)
            if (item.slot.type != NX_SEED_UNIFORM) replacement.push_back(item);
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    for (size_t i = 0; i < batch.slotCount; ++i) {
        const auto& s = batch.slots[i];
        const auto& v = batch.values[i];
        if (v.set != s.set || v.binding != s.binding || v.stageMask != s.stageMask ||
            v.type != s.type || v.write || v.element || v.globalKind) return NX_MLN_BAD_ARGUMENT;
        const auto rc = store(replacement,s,v.bytes,v.byteCount,false);
        if (rc != NX_MLN_OK) return rc;
    }
    r->pass.bindings.swap(replacement);
    return NX_MLN_OK;
}
Status nvnCommandBufferUpdateUniformBuffer(const Recorder& r, uint32_t set, uint32_t binding,
                                           size_t offset, const void* bytes, size_t count) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    auto& table = r->pass.bindings;
    const auto it = position(table,{set,binding});
    if (it == table.end() || it->slot.set != set || it->slot.binding != binding) return NX_MLN_BAD_STATE;
    if (it->slot.type != NX_SEED_UNIFORM) return NX_MLN_BAD_STATE;
    if (!bytes || !detail::inside(it->bytes.size(),offset,count)) return NX_MLN_BAD_ARGUMENT;
    std::memcpy(it->bytes.data()+offset,bytes,count);
    return NX_MLN_OK;
}
Status nvnCommandBufferBarrier(const Recorder& r) {
    if (!active(r)) return NX_MLN_BAD_STATE;
    if (r->pass.started) return r->pass.commands.barrier();
    r->pass.initialBarrier = true;
    return NX_MLN_OK;
}
Status nvnCommandBufferDrawArrays(const Recorder& r, NxMlnTopology primitive, uint32_t first, uint32_t count) {
    return draw(r,primitive,{0,0,first,count},0,1,0,false);
}
Status nvnCommandBufferDrawArraysInstanced(const Recorder& r, NxMlnTopology primitive,
                                           uint32_t first, uint32_t count, uint32_t n, uint32_t start) {
    return draw(r,primitive,{0,0,first,count},0,n,start,false);
}
Status nvnCommandBufferDrawElements(const Recorder& r, NxMlnTopology primitive, Indices indices) {
    return draw(r,primitive,indices,0,1,0,true);
}
Status nvnCommandBufferDrawElementsBaseVertex(const Recorder& r, NxMlnTopology primitive,
                                              Indices indices, int32_t base) {
    return draw(r,primitive,indices,base,1,0,true);
}
Status nvnCommandBufferDrawElementsInstanced(const Recorder& r, NxMlnTopology primitive,
                                             Indices indices, int32_t base, uint32_t n, uint32_t start) {
    return draw(r,primitive,indices,base,n,start,true);
}
Status nvnCommandBufferEndRecording(const Recorder& r, CommandBuffer& out) {
    if (!active(r) || !r->pass.started) return NX_MLN_BAD_STATE;
    const auto rc = r->pass.commands.endRecording();
    if (rc != NX_MLN_OK) { r->pass.failed = true; return rc; }
    r->emit(out);
    return NX_MLN_OK;
}
Status cancelRecording(const Recorder& r) {
    if (!r || !r->pass.recording) return NX_MLN_BAD_STATE;
    r->pass = {};
    return NX_MLN_OK;
}
} // namespace nvn2maleoon::api
