#pragma once
#include <nvn2maleoon/device.hpp>

namespace nvn2maleoon::api {
// A mapping is borrowed. The host owns its storage for the full lifetime
// of the pool and its views. Cache management uses pool-relative offsets.
enum class CacheAction { Flush, Invalidate };
using CacheOperation = Status (*)(void* user, CacheAction op, size_t offset, size_t size);
struct Mapping {
    void* bytes{};
    size_t size{};
    CacheOperation cache{};
    void* user{};
};
enum class PoolFlags : unsigned { Coherent, ExplicitCache };
struct MemoryPoolBuilder {
    std::weak_ptr<const DeviceContext> device;
    Mapping mapping{};
    PoolFlags flags{};
};
struct PoolInfo {
    Device device;
    Mapping mapping;
    PoolFlags flags;
    mutable std::string label;
    PoolInfo(Device d, const MemoryPoolBuilder& b) :
        device(std::move(d)), mapping(b.mapping), flags(b.flags) {}
};
using MemoryPool = std::shared_ptr<const PoolInfo>;

// Keep the backing allocation alive and retain a bound on the visible
// region. This address is never a physical address or a CPU pointer.
struct Address {
    MemoryPool pool;
    size_t offset{}, size{};
};
Status nvnMemoryPoolBuilderSetDefaults(MemoryPoolBuilder&);
Status nvnMemoryPoolBuilderSetDevice(MemoryPoolBuilder&, const Device&);
Status nvnMemoryPoolBuilderSetFlags(MemoryPoolBuilder&, PoolFlags);
Status nvnMemoryPoolBuilderSetStorage(MemoryPoolBuilder&, Mapping);
Status nvnMemoryPoolBuilderGetDevice(const MemoryPoolBuilder&, Device& out);
Status nvnMemoryPoolBuilderGetFlags(const MemoryPoolBuilder&, PoolFlags& out);
Status nvnMemoryPoolBuilderGetMemory(const MemoryPoolBuilder&, void*& out);
Status nvnMemoryPoolBuilderGetSize(const MemoryPoolBuilder&, size_t& out);

Status nvnMemoryPoolInitialize(MemoryPool&, const MemoryPoolBuilder&);
Status nvnMemoryPoolFinalize(MemoryPool&);
Status nvnMemoryPoolSetDebugLabel(const MemoryPool&, std::string_view);
Status nvnMemoryPoolGetFlags(const MemoryPool&, PoolFlags& out);
Status nvnMemoryPoolGetSize(const MemoryPool&, size_t& out);
Status nvnMemoryPoolMap(const MemoryPool&, void*& out);
Status nvnMemoryPoolFlushMappedRange(const MemoryPool&, size_t offset, size_t size);
Status nvnMemoryPoolInvalidateMappedRange(const MemoryPool&, size_t offset, size_t size);
Status nvnMemoryPoolGetBufferAddress(const MemoryPool&, Address& out);

struct BufferBuilder {
    std::weak_ptr<const DeviceContext> device;
    std::weak_ptr<const PoolInfo> pool;
    size_t offset{}, size{};
};
struct BufferInfo {
    const Address region;
    const uint64_t id;
    mutable std::string label;
    BufferInfo(Address a, uint64_t value) : region(std::move(a)), id(value) {}
};
using Buffer = std::shared_ptr<const BufferInfo>;
Status nvnBufferBuilderSetDefaults(BufferBuilder&);
Status nvnBufferBuilderSetDevice(BufferBuilder&, const Device&);
Status nvnBufferBuilderSetStorage(BufferBuilder&, const MemoryPool&, size_t offset, size_t size);
Status nvnBufferBuilderGetDevice(const BufferBuilder&, Device& out);
Status nvnBufferBuilderGetMemoryPool(const BufferBuilder&, MemoryPool& out);
Status nvnBufferBuilderGetMemoryOffset(const BufferBuilder&, size_t& out);
Status nvnBufferBuilderGetSize(const BufferBuilder&, size_t& out);
Status nvnBufferInitialize(Buffer&, const BufferBuilder&);
Status nvnBufferFinalize(Buffer&);
Status nvnBufferMap(const Buffer&, void*& out);
Status nvnBufferGetAddress(const Buffer&, Address& out);
Status nvnBufferGetMemoryPool(const Buffer&, MemoryPool& out);
Status nvnBufferGetMemoryOffset(const Buffer&, size_t& out);
Status nvnBufferGetSize(const Buffer&, size_t& out);
Status nvnBufferSetDebugLabel(const Buffer&, std::string_view);
Status nvnBufferGetDebugID(const Buffer&, uint64_t& out);
Status nvnBufferFlushMappedRange(const Buffer&, size_t offset, size_t size);
Status nvnBufferInvalidateMappedRange(const Buffer&, size_t offset, size_t size);

// Events are CPU-visible words with explicit cache maintenance. Serialize
// host access, and finish any GPU writers before inspecting the word.
struct EventBuilder {
    std::weak_ptr<const PoolInfo> pool;
    size_t offset{};
};
struct EventInfo {
    const Address word;
    explicit EventInfo(Address address) : word(std::move(address)) {}
};
using Event = std::shared_ptr<const EventInfo>;
enum class SignalMode { Store, Add };
Status nvnEventBuilderSetDefaults(EventBuilder&);
Status nvnEventBuilderSetStorage(EventBuilder&, const MemoryPool&, size_t offset);
Status nvnEventBuilderGetMemoryPool(const EventBuilder&, MemoryPool& out);
Status nvnEventBuilderGetMemoryOffset(const EventBuilder&, size_t& out);
Status nvnEventBuilderGetStorage(const EventBuilder&, Address& out);
Status nvnEventInitialize(Event&, const EventBuilder&);
Status nvnEventFinalize(Event&);
Status nvnEventGetMemoryPool(const Event&, MemoryPool& out);
Status nvnEventGetMemoryOffset(const Event&, size_t& out);
Status nvnEventGetValue(const Event&, uint32_t& out);
Status nvnEventSignal(const Event&, SignalMode, uint32_t value);
} // namespace nvn2maleoon::api
