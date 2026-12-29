# Host memory and events / 宿主内存与事件

[Header](../include/nvn2maleoon/memory.hpp) · [Tests](../tests/memory.cpp)

The host supplies a contiguous CPU mapping and keeps it valid for all
references to that pool. A buffer retains a validated subrange of a pool.
An `Address` holds the pool, an offset and a size. It carries no native GPU
address or right to access memory outside the mapping. Keep the owner of
the external allocation alive until every reference is gone.

## Creating a buffer

```cpp
#include <nvn2maleoon/memory.hpp>

nvn2maleoon::Status makeBuffer(const nvn2maleoon::api::Device& device,
                               nvn2maleoon::api::Mapping mapping,
                               nvn2maleoon::api::MemoryPool& pool,
                               nvn2maleoon::api::Buffer& buffer) {
    using namespace nvn2maleoon::api;
    if (pool || buffer || mapping.size < 128) return NX_MLN_BAD_ARGUMENT;
    MemoryPoolBuilder mb;
    auto rc = nvnMemoryPoolBuilderSetDevice(mb,device);
    if (rc == NX_MLN_OK) rc = nvnMemoryPoolBuilderSetStorage(mb,mapping);
    if (rc == NX_MLN_OK && mapping.cache)
        rc = nvnMemoryPoolBuilderSetFlags(mb,PoolFlags::ExplicitCache);
    if (rc == NX_MLN_OK) rc = nvnMemoryPoolInitialize(pool,mb);
    if (rc != NX_MLN_OK) return rc;
    BufferBuilder bb;
    rc = nvnBufferBuilderSetDevice(bb,device);
    if (rc == NX_MLN_OK) rc = nvnBufferBuilderSetStorage(bb,pool,32,96);
    if (rc == NX_MLN_OK) rc = nvnBufferInitialize(buffer,bb);
    if (rc != NX_MLN_OK) nvnMemoryPoolFinalize(pool);
    return rc;
}
```

The default pool expects coherent CPU storage. For a noncoherent mapping
set `PoolFlags::ExplicitCache` and supply a cache callback. Buffer offsets
are translated to absolute offsets inside the pool only after range checks.
A callback receives either `CacheAction::Flush` or `CacheAction::Invalidate`.
No callback can retire the object whose operation is in progress.
Allocation exceptions map to `NX_MLN_NO_MEMORY` and other callback
exceptions to `NX_MLN_DRIVER_ERROR`.

Builders use weak references. A finalized pool cannot be revived by using
a stale builder. A live buffer, event, texture, range or extra strong
handle makes pool finalization return `NX_MLN_BUSY`. Drop temporary
references before finalizing each object in reverse order.

## Events

Events operate on aligned 32-bit offsets. Serialize host operations and
wait for external writers first. A read invalidates the range when
required. An additive signal reads the current word and adds modulo
2³². A store or add writes the CPU word before flushing it. If a flush
fails, retry that flush directly. Repeating the addition changes the value
again. Use a [queue fence](queue.md) for actual GPU completion.

## 接入约定

映射内存归宿主管理。缓冲区、事件、纹理和返回的区间对象会保留内存池，销毁前先释放这些引用。非一致性映射必须提供缓存回调。所有区间按字节检查，缓冲区内偏移会转换成池内偏移。事件写入后若刷新失败，只重试刷新，避免重复执行加法。GPU 完成状态由队列的同步对象判定。

本模块没有实现虚拟内存重映射。向原生顶点或索引缓冲上传时，宿主仍需选择对应的后端资源，明确传入有效区间。
