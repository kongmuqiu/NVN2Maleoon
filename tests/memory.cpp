#include <nvn2maleoon/memory.hpp>
#include "api_check.hpp"
#include <array>

namespace {
using namespace nvn2maleoon;
using namespace nvn2maleoon::api;
struct Log {
    CacheAction last{};
    size_t offset{}, span{}, calls{};
    Status next{NX_MLN_OK};
    static Status cache(void* context, CacheAction action, size_t offset, size_t span) {
        auto& log = *static_cast<Log*>(context);
        ++log.calls;
        log.last = action;
        log.offset = offset;
        log.span = span;
        return log.next;
    }
};

struct CallbackOwner {
    MemoryPool pool;
    Buffer buffer;
    Event event;
    enum class Action { Pool, Buffer, Event, FailAllocation, FailOther } action{Action::Pool};
    size_t calls{};
    static Status cache(void* user, CacheAction, size_t, size_t) {
        auto& owner = *static_cast<CallbackOwner*>(user);
        ++owner.calls;
        switch (owner.action) {
        case Action::Pool:
            CHECK(nvnMemoryPoolFinalize(owner.pool) == NX_MLN_BUSY && owner.pool);
            break;
        case Action::Buffer:
            CHECK(nvnBufferFinalize(owner.buffer) == NX_MLN_BUSY && owner.buffer);
            break;
        case Action::Event:
            CHECK(nvnEventFinalize(owner.event) == NX_MLN_BUSY && owner.event);
            break;
        case Action::FailAllocation:
            throw std::bad_alloc{};
        case Action::FailOther:
            throw 1;
        }
        return NX_MLN_OK;
    }
};

void testCallbackLifetime() {
    NullBackend backend;
    Device device;
    std::array<uint8_t,64> storage{};
    CallbackOwner owner;
    using Action = CallbackOwner::Action;
    MemoryPoolBuilder pb{};
    OK(nvnDeviceInitialize(device,{},backend));
    OK(nvnMemoryPoolBuilderSetDevice(pb,device));
    OK(nvnMemoryPoolBuilderSetFlags(pb,PoolFlags::ExplicitCache));
    OK(nvnMemoryPoolBuilderSetStorage(pb,{storage.data(),storage.size(),CallbackOwner::cache,&owner}));
    OK(nvnMemoryPoolInitialize(owner.pool,pb));
    OK(nvnMemoryPoolFlushMappedRange(owner.pool,0,4));
    OK(nvnMemoryPoolInvalidateMappedRange(owner.pool,0,4));
    CHECK(owner.calls == 2);

    BufferBuilder bb{};
    OK(nvnBufferBuilderSetDevice(bb,device));
    OK(nvnBufferBuilderSetStorage(bb,owner.pool,4,16));
    OK(nvnBufferInitialize(owner.buffer,bb));
    owner.action = Action::Buffer;
    OK(nvnBufferInvalidateMappedRange(owner.buffer,0,4));
    OK(nvnBufferFlushMappedRange(owner.buffer,0,4));
    CHECK(owner.calls == 4);
    owner.action = Action::FailAllocation;
    CHECK(nvnBufferFlushMappedRange(owner.buffer,0,4) == NX_MLN_NO_MEMORY);
    OK(nvnBufferFinalize(owner.buffer));

    EventBuilder eb{};
    OK(nvnEventBuilderSetStorage(eb,owner.pool,32));
    OK(nvnEventInitialize(owner.event,eb));
    owner.action = Action::Event;
    OK(nvnEventSignal(owner.event,SignalMode::Store,7));
    OK(nvnEventSignal(owner.event,SignalMode::Add,5));
    uint32_t result{};
    OK(nvnEventGetValue(owner.event,result));
    CHECK(result == 12 && owner.calls == 9);
    owner.action = Action::FailOther;
    result = 99;
    CHECK(nvnEventGetValue(owner.event,result) == NX_MLN_DRIVER_ERROR && result == 99);
    CHECK(nvnEventSignal(owner.event,SignalMode::Add,2) == NX_MLN_DRIVER_ERROR);
    owner.action = Action::Event;
    OK(nvnEventGetValue(owner.event,result));
    CHECK(result == 12);
    OK(nvnEventFinalize(owner.event));
    OK(nvnMemoryPoolFinalize(owner.pool));
    OK(nvnDeviceFinalize(device));
}

void test() {
    NullBackend mock;
    Device device, other, owner;
    DeviceBuilder db{42};
    uint32_t number = 42;
    OK(nvnDeviceBuilderSetDefaults(db));
    CHECK(nvnDeviceBuilderSetFlags(db,42) == NX_MLN_UNSUPPORTED);
    OK(nvnDeviceBuilderSetFlags(db,0));
    OK(nvnDeviceBuilderGetFlags(db,number));
    CHECK(!number);
    OK(nvnDeviceInitialize(device,db,mock));
    OK(nvnDeviceInitialize(other,db,mock));
    CHECK(nvnDeviceInitialize(device,db,mock) == NX_MLN_BAD_STATE);
    OK(nvnDeviceGetFlags(device,number));
    CHECK(number==0);
    OK(nvnDeviceGetInteger(device,DeviceLimit::VertexAttributes,number));
    CHECK(number==16);
    OK(nvnDeviceGetInteger(device,DeviceLimit::InFlightPasses,number));
    CHECK(number==1);
    CHECK(nvnDeviceGetInteger(device,static_cast<DeviceLimit>(99),number) == NX_MLN_UNSUPPORTED);

    std::array<uint8_t,128> space{};
    Log log;
    size_t bytes = SIZE_MAX;
    void* ptr = nullptr;
    PoolFlags flags{};
    MemoryPoolBuilder mb;
    MemoryPool pool, parent;
    Address view;
    OK(nvnMemoryPoolBuilderSetDefaults(mb));
    CHECK(nvnMemoryPoolInitialize(pool,mb) == NX_MLN_BAD_STATE);
    CHECK(nvnMemoryPoolBuilderSetStorage(mb,{nullptr,128}) == NX_MLN_BAD_ARGUMENT);
    OK(nvnMemoryPoolBuilderSetDevice(mb,device));
    OK(nvnMemoryPoolBuilderSetFlags(mb,PoolFlags::ExplicitCache));
    OK(nvnMemoryPoolBuilderSetStorage(mb,{space.data(),space.size()}));
    CHECK(nvnMemoryPoolInitialize(pool,mb) == NX_MLN_BAD_ARGUMENT);
    OK(nvnMemoryPoolBuilderSetStorage(mb,{space.data(),space.size(),Log::cache,&log}));
    OK(nvnMemoryPoolBuilderGetDevice(mb,owner));
    CHECK(owner == device);
    OK(nvnMemoryPoolBuilderGetFlags(mb,flags));
    CHECK(flags == PoolFlags::ExplicitCache);
    OK(nvnMemoryPoolBuilderGetSize(mb,bytes));
    CHECK(bytes == space.size());
    OK(nvnMemoryPoolBuilderGetMemory(mb,ptr));
    CHECK(ptr == space.data());
    OK(nvnMemoryPoolInitialize(pool,mb));
    OK(nvnMemoryPoolBuilderSetDefaults(mb));
    owner.reset();
    CHECK(nvnDeviceFinalize(device) == NX_MLN_BUSY);
    OK(nvnMemoryPoolSetDebugLabel(pool,"pool"));
    CHECK(pool->label == "pool");
    OK(nvnMemoryPoolGetFlags(pool,flags));
    CHECK(flags == PoolFlags::ExplicitCache);
    OK(nvnMemoryPoolGetSize(pool,bytes));
    CHECK(bytes == 128);
    OK(nvnMemoryPoolMap(pool,ptr));
    CHECK(ptr == space.data());
    OK(nvnMemoryPoolGetBufferAddress(pool,view));
    CHECK(view.pool == pool && view.size == 128 && !view.offset);
    OK(nvnMemoryPoolFlushMappedRange(pool,5,123));
    CHECK(log.calls == 1 && log.span == 123 && log.offset == 5 && log.last == CacheAction::Flush);
    OK(nvnMemoryPoolInvalidateMappedRange(pool,0,128));
    CHECK(log.calls == 2 && log.last == CacheAction::Invalidate);
    CHECK(nvnMemoryPoolFlushMappedRange(pool,SIZE_MAX,2) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnMemoryPoolInvalidateMappedRange(pool,4,SIZE_MAX) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnMemoryPoolFlushMappedRange(pool,128,0) == NX_MLN_BAD_ARGUMENT && log.calls == 2);

    BufferBuilder bb;
    Buffer buf;
    OK(nvnBufferBuilderSetDefaults(bb));
    OK(nvnBufferBuilderSetDevice(bb,other));
    OK(nvnBufferBuilderSetStorage(bb,pool,16,100));
    CHECK(nvnBufferInitialize(buf,bb) == NX_MLN_BAD_STATE);
    OK(nvnBufferBuilderSetDevice(bb,device));
    CHECK(nvnBufferBuilderSetStorage(bb,pool,29,100) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnBufferBuilderSetStorage(bb,pool,64,SIZE_MAX) == NX_MLN_BAD_ARGUMENT);
    OK(nvnBufferBuilderGetDevice(bb,owner));
    CHECK(owner == device);
    OK(nvnBufferBuilderGetMemoryPool(bb,parent));
    CHECK(parent == pool);
    OK(nvnBufferBuilderGetMemoryOffset(bb,bytes));
    CHECK(bytes == 16);
    OK(nvnBufferBuilderGetSize(bb,bytes));
    CHECK(bytes == 100);
    OK(nvnBufferInitialize(buf,bb));
    OK(nvnBufferBuilderSetDefaults(bb));
    OK(nvnBufferMap(buf,ptr));
    CHECK(ptr == space.data()+16);
    OK(nvnBufferGetMemoryPool(buf,parent));
    CHECK(parent == pool);
    OK(nvnBufferGetMemoryOffset(buf,bytes));
    CHECK(bytes == 16);
    OK(nvnBufferGetSize(buf,bytes));
    CHECK(bytes == 100);
    OK(nvnBufferGetAddress(buf,view));
    CHECK(view.pool == pool && view.offset == 16 && view.size == 100);
    OK(nvnBufferSetDebugLabel(buf,"index-buffer"));
    uint64_t id = 0;
    OK(nvnBufferGetDebugID(buf,id));
    CHECK(id != 0 && buf->label == "index-buffer");
    OK(nvnBufferFlushMappedRange(buf,90,10));
    CHECK(log.offset == 106 && log.span == 10 && log.last == CacheAction::Flush);
    OK(nvnBufferInvalidateMappedRange(buf,8,24));
    CHECK(log.offset == 24 && log.span == 24 && log.last == CacheAction::Invalidate);
    CHECK(nvnBufferFlushMappedRange(buf,0,101) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnBufferInvalidateMappedRange(buf,24,SIZE_MAX) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnBufferInvalidateMappedRange(buf,SIZE_MAX,1) == NX_MLN_BAD_ARGUMENT);
    CHECK(log.calls == 4);
    view = {};
    parent.reset();
    owner.reset();
    CHECK(nvnMemoryPoolFinalize(pool) == NX_MLN_BUSY);
    OK(nvnBufferFinalize(buf));
    CHECK(nvnBufferGetAddress(buf,view) == NX_MLN_BAD_STATE);

    EventBuilder eb;
    Event event;
    OK(nvnEventBuilderSetDefaults(eb));
    CHECK(nvnEventBuilderSetStorage(eb,pool,126) == NX_MLN_BAD_ARGUMENT);
    CHECK(nvnEventBuilderSetStorage(eb,pool,128) == NX_MLN_BAD_ARGUMENT);
    OK(nvnEventBuilderSetStorage(eb,pool,124));
    OK(nvnEventBuilderGetMemoryPool(eb,parent));
    CHECK(parent == pool);
    OK(nvnEventBuilderGetMemoryOffset(eb,bytes));
    CHECK(bytes == 124);
    OK(nvnEventBuilderGetStorage(eb,view));
    CHECK(view.pool == pool && view.offset == 124 && view.size == 4);
    OK(nvnEventInitialize(event,eb));
    OK(nvnEventGetMemoryPool(event,parent));
    CHECK(parent == pool);
    OK(nvnEventGetMemoryOffset(event,bytes));
    CHECK(bytes == 124);
    OK(nvnEventSignal(event,SignalMode::Store,UINT32_MAX));
    CHECK(log.offset == 124 && log.span == 4 && log.last == CacheAction::Flush);
    OK(nvnEventSignal(event,SignalMode::Add,2));
    OK(nvnEventGetValue(event,number));
    CHECK(number == 1 && log.last == CacheAction::Invalidate && log.calls == 8);
    log.next = NX_MLN_DEVICE_LOST;
    CHECK(nvnEventSignal(event,SignalMode::Add,7) == NX_MLN_DEVICE_LOST);
    log.next = NX_MLN_OK;
    OK(nvnEventGetValue(event,number));
    CHECK(number == 1);
    view = {};
    parent.reset();
    CHECK(nvnMemoryPoolFinalize(pool) == NX_MLN_BUSY);
    OK(nvnEventFinalize(event));
    OK(nvnMemoryPoolFinalize(pool));
    CHECK(nvnEventInitialize(event,eb) == NX_MLN_BAD_STATE);
    OK(nvnDeviceFinalize(other));
    OK(nvnDeviceFinalize(device));
}
} // namespace

int main(int argc, char** argv) {
    test();
    testCallbackLifetime();
    return check_api::finish(argc,argv);
}
