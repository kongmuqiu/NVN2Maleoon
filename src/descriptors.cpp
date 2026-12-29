// SPDX-License-Identifier: MIT
#include <nvn2maleoon/descriptors.hpp>
#include <algorithm>
#include <cstring>
#include <list>
#include <map>
#include <mutex>
#include <vector>

namespace nvn2maleoon::api {
namespace descriptor_detail {
// The registry tracks mapped address intervals, never GPU addresses.
// Texture aliases may overlap one another. Writable table storage may
// overlap neither another table nor a registered or retained texture.
struct Span { uintptr_t start; size_t bytes; };
struct Ranges {
    std::mutex mutex;
    std::list<Span> tables, textures;
};
struct Reservation {
    std::shared_ptr<Ranges> registry;
    bool table{};
    std::list<Span>::iterator index;
    ~Reservation() {
        if (!registry) return;
        std::lock_guard<std::mutex> lock(registry->mutex);
        (table ? registry->tables : registry->textures).erase(index);
    }
};

struct Entry {
    Device device;
    DescriptorBinding binding;
    Entry(Device owner, DescriptorBinding b) : device(std::move(owner)), binding(std::move(b)) {}
};
using Current = std::shared_ptr<const Entry>;
struct Table {
    const Address region;
    const DescriptorTableLayout layout;
    std::shared_ptr<const Reservation> storage;
    std::map<size_t, Current> slots;
    std::string label;
    bool writing{};
    Table(Address a, DescriptorTableLayout l, std::shared_ptr<const Reservation> claim)
        : region(std::move(a)), layout(l), storage(std::move(claim)) {}
};

struct Access {
    static std::shared_ptr<const Reservation>& storage(DescriptorBinding& b) { return b.storage_; }
    static bool retained(const DescriptorBinding& b) { return bool(b.storage_); }
    static void key(DescriptorHandle& out, DescriptorKind kind, const Current& primary,
                    const Current& sampler = {}) {
        out.kind_ = kind;
        out.primary_ = primary;
        out.sampler_ = sampler;
    }
    static Status resolve(const Device& d, const DescriptorHandle& key, DescriptorSnapshot& out) {
        if (!d || out) return NX_MLN_BAD_STATE;
        auto primary = key.primary_.lock();
        if (!primary || primary->device != d) return NX_MLN_BAD_STATE;
        auto value = primary->binding;
        value.kind = key.kind_;
        if (key.kind_ == DescriptorKind::Combined) {
            auto second = key.sampler_.lock();
            if (!second || second->device != d) return NX_MLN_BAD_STATE;
            value.sampler = second->binding.sampler;
        }
        return detail::create(out,std::move(value));
    }
};
} // namespace descriptor_detail

struct TexturePoolState : descriptor_detail::Table { using Table::Table; };
struct SamplerPoolState : descriptor_detail::Table { using Table::Table; };

namespace {
using namespace descriptor_detail;

Status reserveRegion(const Address& a, bool table, std::shared_ptr<const Reservation>& out) {
    if (!a.pool || !a.pool->mapping.bytes || !detail::inside(a.pool->mapping.size,a.offset,a.size) ||
        a.offset+a.size > size_t(PTRDIFF_MAX)) return NX_MLN_BAD_ARGUMENT;
    const auto base = reinterpret_cast<uintptr_t>(a.pool->mapping.bytes);
    if (a.offset+a.size-1 > UINTPTR_MAX-base) return NX_MLN_BAD_ARGUMENT;
    const Span range{base+a.offset,a.size};
    const auto overlaps = [&](const Span& other) {
        return range.start <= other.start ? other.start-range.start < range.bytes :
                                            range.start-other.start < other.bytes;
    };
    try {
        static auto registry = std::make_shared<Ranges>();
        auto claim = std::make_shared<Reservation>();
        {
            std::lock_guard<std::mutex> lock(registry->mutex);
            auto& tables = registry->tables;
            auto& textures = registry->textures;
            if (std::any_of(tables.begin(),tables.end(),overlaps) ||
                (table && std::any_of(textures.begin(),textures.end(),overlaps))) return NX_MLN_BUSY;
            auto& list = table ? tables : textures;
            claim->index = list.insert(list.end(),range);
            claim->table = table;
            claim->registry = registry;
        }
        out = std::move(claim);
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    return NX_MLN_OK;
}

template<class Pool>
Status initialize(Pool& out, const MemoryPool& memory, size_t offset, DescriptorTableLayout l) {
    if (out) return NX_MLN_BAD_STATE;
    if (!memory || !memory->device || !memory->mapping.bytes) return NX_MLN_BAD_ARGUMENT;
    if (!l.slots || !l.stride || !l.alignment || !l.payload || l.payload > l.stride ||
        offset % l.alignment || l.stride % l.alignment ||
        reinterpret_cast<uintptr_t>(memory->mapping.bytes) % l.alignment ||
        offset > memory->mapping.size || l.slots > (memory->mapping.size-offset)/l.stride)
        return NX_MLN_BAD_ARGUMENT;
    Address area{memory,offset,l.slots*l.stride};
    std::shared_ptr<const Reservation> claim;
    const auto rc = reserveRegion(area,true,claim);
    if (rc != NX_MLN_OK) return rc;
    return detail::create(out,std::move(area),l,std::move(claim));
}

Status writable(const Table* table, size_t slot) {
    if (!table) return NX_MLN_BAD_STATE;
    if (table->writing) return NX_MLN_BUSY;
    if (slot >= table->layout.slots) return NX_MLN_BAD_ARGUMENT;
    return NX_MLN_OK;
}

Status publish(Table& table, size_t index, DescriptorBinding binding) {
    try {
        auto entry = std::make_shared<const Entry>(table.region.pool->device,std::move(binding));
        // A new control block is the registration identity, including when
        // the caller re-registers the same texture and identical view.
        table.slots.insert_or_assign(index,std::move(entry));
    } catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    return NX_MLN_OK;
}

Status prepareTexture(const Texture& texture, const TextureView& view, DescriptorBinding& b) {
    auto rc = nvnTextureGetViewOffset(texture,view,b.viewOffset);
    if (rc != NX_MLN_OK) return rc;
    TextureTarget target;
    TextureFormat format;
    TextureSwizzle swizzle;
    uint32_t levels, layers;
    if ((rc = nvnTextureGetWidth(texture,b.width)) != NX_MLN_OK ||
        (rc = nvnTextureGetHeight(texture,b.height)) != NX_MLN_OK ||
        (rc = nvnTextureGetDepth(texture,layers)) != NX_MLN_OK ||
        (rc = nvnTextureGetLevels(texture,levels)) != NX_MLN_OK ||
        (rc = nvnTextureGetFormat(texture,format)) != NX_MLN_OK ||
        (rc = nvnTextureGetTarget(texture,target)) != NX_MLN_OK ||
        (rc = nvnTextureGetSwizzle(texture,swizzle)) != NX_MLN_OK) return rc;
    b.texture = texture;
    b.view = view;
    b.view.target = view.target.value_or(target);
    b.view.format = view.format.value_or(format);
    b.view.swizzle = view.swizzle.value_or(swizzle);
    // The texture interface already checked the ranges, including the
    // upper bound of 32 levels and any array-to-2D reinterpretation.
    if (!b.view.levels) b.view.levels = levels-view.firstLevel;
    if (!b.view.layers) b.view.layers = target == TextureTarget::TwoDArray ? layers-view.firstLayer : 1;
    b.width = std::max(1u,b.width>>view.firstLevel);
    b.height = std::max(1u,b.height>>view.firstLevel);
    b.depth = target == TextureTarget::ThreeD ? std::max(1u,layers>>view.firstLevel) : b.view.layers;
    return NX_MLN_OK;
}

Status insertTexture(const TexturePool& pool, size_t slot, const Texture& texture,
                     const TextureView& view, DescriptorKind kind, ImageAccess access) {
    auto rc = writable(pool.get(),slot);
    if (rc != NX_MLN_OK) return rc;
    Address a;
    if ((rc = nvnTextureGetTextureAddress(texture,a)) != NX_MLN_OK) return rc;
    if (a.pool->device != pool->region.pool->device) return NX_MLN_BAD_STATE;
    DescriptorBinding b;
    b.kind = kind;
    b.access = access;
    if ((rc = prepareTexture(texture,view,b)) != NX_MLN_OK) return rc;
    if (kind == DescriptorKind::Image) {
        if (access != ImageAccess::ReadOnly && access != ImageAccess::WriteOnly &&
            access != ImageAccess::ReadWrite) return NX_MLN_UNSUPPORTED;
        if (b.view.levels != 1 || *b.view.swizzle != identitySwizzle ||
            (*b.view.format != TextureFormat::R8 && *b.view.format != TextureFormat::RG8 &&
             *b.view.format != TextureFormat::RGBA8)) return NX_MLN_UNSUPPORTED;
        TextureFlags flags;
        if ((rc = nvnTextureGetFlags(texture,flags)) != NX_MLN_OK) return rc;
        if (access != ImageAccess::ReadOnly && flags == TextureFlags::LinearReadOnly)
            return NX_MLN_BAD_STATE;
    }
    if ((rc = reserveRegion(a,false,Access::storage(b))) != NX_MLN_OK) return rc;
    return publish(*pool,slot,std::move(b));
}

Status findEntry(const Device& d, const Table* pool, size_t index, DescriptorKind kind, Current& out) {
    if (!d || !pool || pool->region.pool->device != d) return NX_MLN_BAD_STATE;
    if (index >= pool->layout.slots) return NX_MLN_BAD_ARGUMENT;
    const auto found = pool->slots.find(index);
    if (found == pool->slots.end() || found->second->binding.kind != kind) return NX_MLN_BAD_STATE;
    out = found->second;
    return NX_MLN_OK;
}

Status single(const Device& d, const Table* pool, size_t index, DescriptorKind kind, DescriptorHandle& out) {
    Current entry;
    const auto slotKind = kind == DescriptorKind::TexelFetch ? DescriptorKind::Texture : kind;
    auto rc = findEntry(d,pool,index,slotKind,entry);
    if (rc == NX_MLN_OK) Access::key(out,kind,entry);
    return rc;
}

struct ExportScope {
    Table& owner;
    explicit ExportScope(Table& t) : owner(t) { owner.writing = true; }
    ~ExportScope() { owner.writing = false; }
};

// The caller supplies a format-specific encoder. Stage all rows before
// touching mapped storage. Hold the pool across both kinds of callback.
template<class Pool>
Status writeTable(Pool pool, size_t first, size_t count, DescriptorEncoder encoder) {
    if (!pool) return NX_MLN_BAD_STATE;
    if (pool->writing) return NX_MLN_BUSY;
    const auto& l = pool->layout;
    if (!detail::inside(l.slots,first,count)) return NX_MLN_BAD_ARGUMENT;
    if (!encoder.encode) return NX_MLN_MISSING_API;
    if (count > pool->slots.size()) return NX_MLN_BAD_STATE;
    auto begin = pool->slots.lower_bound(first);
    auto it = begin;
    for (size_t i = 0; i < count; ++i, ++it) {
        if (it == pool->slots.end() || it->first != first+i) return NX_MLN_BAD_STATE;
    }
    ExportScope scope(*pool);
    std::vector<uint8_t> staging;
    if (count > staging.max_size()/l.payload) return NX_MLN_NO_MEMORY;
    try { staging.resize(count*l.payload); }
    catch (const std::bad_alloc&) { return NX_MLN_NO_MEMORY; }
    it = begin;
    for (size_t i = 0; i < count; ++i, ++it) {
        auto rc = encoder.encode(encoder.user,first+i,it->second->binding,
                                 staging.data()+i*l.payload,l.payload);
        if (rc != NX_MLN_OK) return rc;
    }

    const auto& memory = pool->region.pool;
    const auto base = pool->region.offset+first*l.stride;
    auto* dst = static_cast<uint8_t*>(memory->mapping.bytes)+base;
    if (l.stride == l.payload) {
        std::memcpy(dst,staging.data(),staging.size());
        return nvnMemoryPoolFlushMappedRange(memory,base,staging.size());
    }
    for (size_t i = 0; i < count; ++i)
        std::memcpy(dst+i*l.stride,staging.data()+i*l.payload,l.payload);
    for (size_t i = 0; i < count; ++i) {
        auto rc = nvnMemoryPoolFlushMappedRange(memory,base+i*l.stride,l.payload);
        if (rc != NX_MLN_OK) return rc;
    }
    return NX_MLN_OK;
}
} // namespace

Status nvnTexturePoolInitialize(TexturePool& out, const MemoryPool& memory, size_t offset,
                                 DescriptorTableLayout layout) {
    return initialize(out,memory,offset,layout);
}
Status nvnTexturePoolSetDebugLabel(const TexturePool& pool, std::string_view text) {
    return detail::label(pool,text);
}
Status nvnTexturePoolFinalize(TexturePool& pool) {
    if (pool && pool->writing) return NX_MLN_BUSY;
    return detail::release(pool);
}
Status nvnTexturePoolGetMemoryPool(const TexturePool& pool, MemoryPool& out) {
    if (!pool) return NX_MLN_BAD_STATE;
    out = pool->region.pool;
    return NX_MLN_OK;
}
Status nvnTexturePoolGetMemoryOffset(const TexturePool& pool, size_t& out) {
    if (!pool) return NX_MLN_BAD_STATE;
    out = pool->region.offset;
    return NX_MLN_OK;
}
Status nvnTexturePoolGetSize(const TexturePool& pool, size_t& out) {
    if (!pool) return NX_MLN_BAD_STATE;
    out = pool->layout.slots;
    return NX_MLN_OK;
}
Status nvnTexturePoolWriteDescriptorTableData(const TexturePool& pool, size_t first, size_t count,
                                               DescriptorEncoder encoder) {
    return writeTable(pool,first,count,encoder);
}

Status nvnSamplerPoolInitialize(SamplerPool& out, const MemoryPool& memory, size_t offset,
                                 DescriptorTableLayout layout) {
    return initialize(out,memory,offset,layout);
}
Status nvnSamplerPoolSetDebugLabel(const SamplerPool& pool, std::string_view text) {
    return detail::label(pool,text);
}
Status nvnSamplerPoolFinalize(SamplerPool& pool) {
    if (pool && pool->writing) return NX_MLN_BUSY;
    return detail::release(pool);
}
Status nvnSamplerPoolGetMemoryPool(const SamplerPool& pool, MemoryPool& out) {
    if (!pool) return NX_MLN_BAD_STATE;
    out = pool->region.pool;
    return NX_MLN_OK;
}
Status nvnSamplerPoolGetMemoryOffset(const SamplerPool& pool, size_t& out) {
    if (!pool) return NX_MLN_BAD_STATE;
    out = pool->region.offset;
    return NX_MLN_OK;
}
Status nvnSamplerPoolGetSize(const SamplerPool& pool, size_t& out) {
    if (!pool) return NX_MLN_BAD_STATE;
    out = pool->layout.slots;
    return NX_MLN_OK;
}
Status nvnSamplerPoolWriteDescriptorTableData(const SamplerPool& pool, size_t first, size_t count,
                                               DescriptorEncoder encoder) {
    return writeTable(pool,first,count,encoder);
}

Status nvnTexturePoolRegisterTexture(const TexturePool& pool, size_t slot, const Texture& t,
                                     const TextureView& view) {
    return insertTexture(pool,slot,t,view,DescriptorKind::Texture,ImageAccess::ReadOnly);
}

Status nvnTexturePoolRegisterImage(const TexturePool& pool, size_t slot, const Texture& t,
                                   const TextureView& view, ImageAccess access) {
    return insertTexture(pool,slot,t,view,DescriptorKind::Image,access);
}

Status nvnSamplerPoolRegisterSampler(const SamplerPool& pool, size_t slot, const Sampler& sampler) {
    auto rc = writable(pool.get(),slot);
    if (rc != NX_MLN_OK) return rc;
    if (!sampler || sampler->device != pool->region.pool->device) return NX_MLN_BAD_STATE;
    SamplerMinFilter min;
    SamplerMagFilter mag;
    // The sampler getter validates the entire immutable descriptor,
    // including values supplied directly through public C++ structures.
    if ((rc = nvnSamplerGetMinMagFilter(sampler,min,mag)) != NX_MLN_OK) return rc;
    DescriptorBinding b;
    b.kind = DescriptorKind::Sampler;
    b.sampler = sampler;
    return publish(*pool,slot,std::move(b));
}

Status nvnSamplerPoolRegisterSamplerBuilder(const SamplerPool& pool, size_t slot, const SamplerBuilder& b) {
    auto rc = writable(pool.get(),slot);
    if (rc != NX_MLN_OK) return rc;
    if (b.device.lock() != pool->region.pool->device) return NX_MLN_BAD_STATE;
    Sampler sampler;
    rc = nvnSamplerInitialize(sampler,b);
    return rc == NX_MLN_OK ? nvnSamplerPoolRegisterSampler(pool,slot,sampler) : rc;
}

Status nvnDeviceGetTextureHandle(const Device& device, const TexturePool& textures, size_t textureSlot,
                                 const SamplerPool& samplers, size_t samplerSlot, DescriptorHandle& out) {
    Current image, sampler;
    auto rc = findEntry(device,textures.get(),textureSlot,DescriptorKind::Texture,image);
    if (rc != NX_MLN_OK) return rc;
    rc = findEntry(device,samplers.get(),samplerSlot,DescriptorKind::Sampler,sampler);
    if (rc != NX_MLN_OK) return rc;
    if (sampler->binding.sampler->descriptor.compareMode == SamplerCompareMode::reference &&
        *image->binding.view.format != TextureFormat::D32) return NX_MLN_UNSUPPORTED;
    Access::key(out,DescriptorKind::Combined,image,sampler);
    return NX_MLN_OK;
}

Status nvnDeviceGetSeparateTextureHandle(const Device& d, const TexturePool& pool, size_t slot,
                                         DescriptorHandle& out) {
    return single(d,pool.get(),slot,DescriptorKind::Texture,out);
}
Status nvnDeviceGetSeparateSamplerHandle(const Device& d, const SamplerPool& pool, size_t slot,
                                         DescriptorHandle& out) {
    return single(d,pool.get(),slot,DescriptorKind::Sampler,out);
}
Status nvnDeviceGetTexelFetchHandle(const Device& d, const TexturePool& pool, size_t slot,
                                    DescriptorHandle& out) {
    return single(d,pool.get(),slot,DescriptorKind::TexelFetch,out);
}
Status nvnDeviceGetImageHandle(const Device& d, const TexturePool& pool, size_t slot, DescriptorHandle& out) {
    return single(d,pool.get(),slot,DescriptorKind::Image,out);
}

Status resolveDescriptor(const Device& d, const DescriptorHandle& key, DescriptorSnapshot& out) {
    return Access::resolve(d,key,out);
}

Status readDescriptorTexel(const DescriptorSnapshot& snapshot, uint32_t x, uint32_t y, uint32_t z,
                           uint32_t level, void* dst, size_t capacity) {
    const auto b = snapshot;
    if (!b || b->kind != DescriptorKind::TexelFetch || !Access::retained(*b)) return NX_MLN_BAD_STATE;
    return nvnTextureReadTexels(b->texture,b->view,{x,y,z,1,1,1,level},dst,capacity);
}
Status readDescriptorImage(const DescriptorSnapshot& snapshot, const TextureRegion& r,
                           void* dst, size_t capacity) {
    const auto b = snapshot;
    if (!b || b->kind != DescriptorKind::Image || !Access::retained(*b) ||
        (b->access != ImageAccess::ReadOnly && b->access != ImageAccess::ReadWrite)) return NX_MLN_BAD_STATE;
    return nvnTextureReadTexels(b->texture,b->view,r,dst,capacity);
}
Status writeDescriptorImage(const DescriptorSnapshot& snapshot, const TextureRegion& r,
                            const void* src, size_t capacity) {
    const auto b = snapshot;
    if (!b || b->kind != DescriptorKind::Image || !Access::retained(*b) ||
        (b->access != ImageAccess::WriteOnly && b->access != ImageAccess::ReadWrite)) return NX_MLN_BAD_STATE;
    return nvnTextureWriteTexels(b->texture,b->view,r,src,capacity);
}
} // namespace nvn2maleoon::api
