#include <nvn2maleoon/memory.hpp>
#include <atomic>
#include <cstring>

namespace nvn2maleoon::api {
namespace {
template<class T>
Status borrow(const std::weak_ptr<T>& weak, std::shared_ptr<T>& out) {
    auto value = weak.lock();
    if (!value) return NX_MLN_BAD_STATE;
    out = std::move(value);
    return NX_MLN_OK;
}
bool valid(PoolFlags flags) {
    return flags == PoolFlags::Coherent || flags == PoolFlags::ExplicitCache;
}
// Hold the active owner through the host callback. A nested Finalize must
// see an outstanding operation, even if the host owns just one handle.
Status maintain(MemoryPool pool, CacheAction action, size_t offset, size_t size) {
    if (!pool) return NX_MLN_BAD_STATE;
    const auto& m = pool->mapping;
    if (!detail::inside(m.size,offset,size)) return NX_MLN_BAD_ARGUMENT;
    if (pool->flags == PoolFlags::Coherent) return NX_MLN_OK;
    if (!m.cache) return NX_MLN_BAD_STATE;
    try {
        return m.cache(m.user,action,offset,size);
    } catch (const std::bad_alloc&) {
        return NX_MLN_NO_MEMORY;
    } catch (...) {
        return NX_MLN_DRIVER_ERROR;
    }
}
Status syncBuffer(Buffer buffer, CacheAction action, size_t offset, size_t size) {
    if (!buffer) return NX_MLN_BAD_STATE;
    const auto& r = buffer->region;
    if (!detail::inside(r.size,offset,size)) return NX_MLN_BAD_ARGUMENT;
    return maintain(r.pool,action,r.offset+offset,size);
}
uint8_t* data(const Address& region) {
    return static_cast<uint8_t*>(region.pool->mapping.bytes) + region.offset;
}
Status eventWord(const MemoryPool& p, size_t offset) {
    if (!p) return NX_MLN_BAD_STATE;
    if (offset%alignof(uint32_t) || !detail::inside(p->mapping.size,offset,sizeof(uint32_t)))
        return NX_MLN_BAD_ARGUMENT;
    return NX_MLN_OK;
}
} // namespace

Status nvnMemoryPoolBuilderSetDefaults(MemoryPoolBuilder& b) {
    b = {};
    return NX_MLN_OK;
}
Status nvnMemoryPoolBuilderSetDevice(MemoryPoolBuilder& b, const Device& d) {
    if (!d) return NX_MLN_BAD_ARGUMENT;
    b.device = d;
    return NX_MLN_OK;
}
Status nvnMemoryPoolBuilderSetFlags(MemoryPoolBuilder& b, PoolFlags flags) {
    if (!valid(flags)) return NX_MLN_UNSUPPORTED;
    b.flags = flags;
    return NX_MLN_OK;
}
Status nvnMemoryPoolBuilderSetStorage(MemoryPoolBuilder& b, Mapping m) {
    if (!m.bytes || !m.size) return NX_MLN_BAD_ARGUMENT;
    b.mapping = m;
    return NX_MLN_OK;
}
Status nvnMemoryPoolBuilderGetDevice(const MemoryPoolBuilder& b, Device& out) {
    return borrow(b.device,out);
}
Status nvnMemoryPoolBuilderGetFlags(const MemoryPoolBuilder& b, PoolFlags& out) {
    out = b.flags;
    return NX_MLN_OK;
}
Status nvnMemoryPoolBuilderGetMemory(const MemoryPoolBuilder& b, void*& out) {
    out = b.mapping.bytes;
    return NX_MLN_OK;
}
Status nvnMemoryPoolBuilderGetSize(const MemoryPoolBuilder& b, size_t& out) {
    out = b.mapping.size;
    return NX_MLN_OK;
}
Status nvnMemoryPoolInitialize(MemoryPool& pool, const MemoryPoolBuilder& b) {
    auto device = b.device.lock();
    if (!device) return NX_MLN_BAD_STATE;
    if (!valid(b.flags)) return NX_MLN_UNSUPPORTED;
    if (!b.mapping.bytes || !b.mapping.size ||
        (b.flags == PoolFlags::ExplicitCache && !b.mapping.cache)) return NX_MLN_BAD_ARGUMENT;
    return detail::create(pool,std::move(device),b);
}
Status nvnMemoryPoolFinalize(MemoryPool& p) { return detail::release(p); }
Status nvnMemoryPoolSetDebugLabel(const MemoryPool& p, std::string_view text) {
    return detail::label(p,text);
}
Status nvnMemoryPoolGetFlags(const MemoryPool& p, PoolFlags& out) {
    if (!p) return NX_MLN_BAD_STATE;
    out = p->flags;
    return NX_MLN_OK;
}
Status nvnMemoryPoolGetSize(const MemoryPool& p, size_t& out) {
    if (!p) return NX_MLN_BAD_STATE;
    out = p->mapping.size;
    return NX_MLN_OK;
}
Status nvnMemoryPoolMap(const MemoryPool& p, void*& out) {
    if (!p) return NX_MLN_BAD_STATE;
    out = p->mapping.bytes;
    return NX_MLN_OK;
}
Status nvnMemoryPoolGetBufferAddress(const MemoryPool& p, Address& out) {
    if (!p) return NX_MLN_BAD_STATE;
    out = {p,0,p->mapping.size};
    return NX_MLN_OK;
}
Status nvnMemoryPoolFlushMappedRange(const MemoryPool& p, size_t offset, size_t size) {
    return maintain(p,CacheAction::Flush,offset,size);
}
Status nvnMemoryPoolInvalidateMappedRange(const MemoryPool& p, size_t offset, size_t size) {
    return maintain(p,CacheAction::Invalidate,offset,size);
}

Status nvnBufferBuilderSetDefaults(BufferBuilder& b) {
    b = {};
    return NX_MLN_OK;
}
Status nvnBufferBuilderSetDevice(BufferBuilder& b, const Device& d) {
    if (!d) return NX_MLN_BAD_ARGUMENT;
    b.device = d;
    return NX_MLN_OK;
}
Status nvnBufferBuilderSetStorage(BufferBuilder& b, const MemoryPool& p, size_t offset, size_t size) {
    if (!p || !detail::inside(p->mapping.size,offset,size)) return NX_MLN_BAD_ARGUMENT;
    b.pool = p;
    b.offset = offset;
    b.size = size;
    return NX_MLN_OK;
}
Status nvnBufferBuilderGetDevice(const BufferBuilder& b, Device& out) { return borrow(b.device,out); }
Status nvnBufferBuilderGetMemoryPool(const BufferBuilder& b, MemoryPool& out) {
    return borrow(b.pool,out);
}
Status nvnBufferBuilderGetMemoryOffset(const BufferBuilder& b, size_t& out) {
    out = b.offset;
    return NX_MLN_OK;
}
Status nvnBufferBuilderGetSize(const BufferBuilder& b, size_t& out) {
    out = b.size;
    return NX_MLN_OK;
}
Status nvnBufferInitialize(Buffer& buffer, const BufferBuilder& b) {
    if (buffer) return NX_MLN_BAD_STATE;
    auto pool = b.pool.lock();
    if (!pool || !pool->device || b.device.lock() != pool->device) return NX_MLN_BAD_STATE;
    if (!detail::inside(pool->mapping.size,b.offset,b.size)) return NX_MLN_BAD_ARGUMENT;
    static std::atomic<uint64_t> next{1};
    uint64_t id = next.load(std::memory_order_relaxed);
    do {
        if (!id) return NX_MLN_NO_MEMORY;
    } while (!next.compare_exchange_weak(id,id+1,std::memory_order_relaxed));
    return detail::create(buffer,Address{std::move(pool),b.offset,b.size},id);
}
Status nvnBufferFinalize(Buffer& b) { return detail::release(b); }
Status nvnBufferMap(const Buffer& b, void*& out) {
    if (!b) return NX_MLN_BAD_STATE;
    out = data(b->region);
    return NX_MLN_OK;
}
Status nvnBufferGetAddress(const Buffer& b, Address& out) {
    if (!b) return NX_MLN_BAD_STATE;
    out = b->region;
    return NX_MLN_OK;
}
Status nvnBufferGetMemoryPool(const Buffer& b, MemoryPool& out) {
    if (!b) return NX_MLN_BAD_STATE;
    out = b->region.pool;
    return NX_MLN_OK;
}
Status nvnBufferGetMemoryOffset(const Buffer& b, size_t& out) {
    if (!b) return NX_MLN_BAD_STATE;
    out = b->region.offset;
    return NX_MLN_OK;
}
Status nvnBufferGetSize(const Buffer& b, size_t& out) {
    if (!b) return NX_MLN_BAD_STATE;
    out = b->region.size;
    return NX_MLN_OK;
}
Status nvnBufferSetDebugLabel(const Buffer& b, std::string_view text) {
    return detail::label(b,text);
}
Status nvnBufferGetDebugID(const Buffer& b, uint64_t& out) {
    if (!b) return NX_MLN_BAD_STATE;
    out = b->id;
    return NX_MLN_OK;
}
Status nvnBufferFlushMappedRange(const Buffer& b, size_t offset, size_t size) {
    return syncBuffer(b,CacheAction::Flush,offset,size);
}
Status nvnBufferInvalidateMappedRange(const Buffer& b, size_t offset, size_t size) {
    return syncBuffer(b,CacheAction::Invalidate,offset,size);
}

Status nvnEventBuilderSetDefaults(EventBuilder& b) {
    b = {};
    return NX_MLN_OK;
}
Status nvnEventBuilderSetStorage(EventBuilder& b, const MemoryPool& p, size_t offset) {
    const auto rc = eventWord(p,offset);
    if (rc != NX_MLN_OK) return rc;
    b.pool = p;
    b.offset = offset;
    return NX_MLN_OK;
}
Status nvnEventBuilderGetStorage(const EventBuilder& b, Address& out) {
    auto p = b.pool.lock();
    const auto rc = eventWord(p,b.offset);
    if (rc != NX_MLN_OK) return rc;
    out = {std::move(p), b.offset, sizeof(uint32_t)};
    return NX_MLN_OK;
}
Status nvnEventBuilderGetMemoryPool(const EventBuilder& b, MemoryPool& out) {
    return borrow(b.pool,out);
}
Status nvnEventBuilderGetMemoryOffset(const EventBuilder& b, size_t& out) {
    out = b.offset;
    return NX_MLN_OK;
}
Status nvnEventInitialize(Event& event, const EventBuilder& b) {
    Address region;
    const auto rc = nvnEventBuilderGetStorage(b,region);
    if (rc != NX_MLN_OK) return rc;
    return detail::create(event,std::move(region));
}
Status nvnEventFinalize(Event& e) { return detail::release(e); }
Status nvnEventGetMemoryPool(const Event& e, MemoryPool& out) {
    if (!e) return NX_MLN_BAD_STATE;
    out = e->word.pool;
    return NX_MLN_OK;
}
Status nvnEventGetMemoryOffset(const Event& e, size_t& out) {
    if (!e) return NX_MLN_BAD_STATE;
    out = e->word.offset;
    return NX_MLN_OK;
}
Status nvnEventGetValue(const Event& e, uint32_t& out) {
    if (!e) return NX_MLN_BAD_STATE;
    const Event pin = e;
    const auto& word = pin->word;
    const auto rc = maintain(word.pool, CacheAction::Invalidate, word.offset, word.size);
    if (rc == NX_MLN_OK) std::memcpy(&out,data(word),sizeof(out));
    return rc;
}
Status nvnEventSignal(const Event& e, SignalMode op, uint32_t value) {
    if (!e) return NX_MLN_BAD_STATE;
    const Event pin = e;
    const auto& word = pin->word;
    if (op == SignalMode::Add) {
        uint32_t old{};
        const auto rc = nvnEventGetValue(pin,old);
        if (rc != NX_MLN_OK) return rc;
        value += old;
    } else if (op != SignalMode::Store) return NX_MLN_UNSUPPORTED;
    std::memcpy(data(word),&value,sizeof(value));
    // A failed flush means the local word changed but publication failed.
    // Do not repeat an additive signal to retry that publication.
    return maintain(word.pool, CacheAction::Flush, word.offset, word.size);
}
} // namespace nvn2maleoon::api
