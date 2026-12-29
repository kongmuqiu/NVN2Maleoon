# Recording one render pass / 录制一轮绘制

[Header](../include/nvn2maleoon/recording.hpp) · [Behavior tests](../tests/recording.cpp) · [Native test](../tests/engine_pass_probe.h)

## Minimal source example

The host supplies program and vertex handles owned by the device's
renderer. It must hold those resources through the last use of the output
list. A retained [program binding](program.md) can hold the program alive.

```cpp
#include <nvn2maleoon/api.hpp>

nvn2maleoon::Status recordTriangle(const nvn2maleoon::api::Device& device,
                                   const NxMlnTargetPass& target,
                                   nvn2maleoon::Handle program,
                                   nvn2maleoon::Handle vertices,
                                   nvn2maleoon::CommandBuffer& out) {
    using namespace nvn2maleoon::api;
    Recorder r;
    auto rc = nvnCommandBufferInitialize(r,device);
    if (rc != NX_MLN_OK) return rc;
    rc = nvnCommandBufferBeginRecording(r);
    if (rc == NX_MLN_OK) rc = nvnCommandBufferSetRenderTargets(r,target);
    if (rc == NX_MLN_OK) rc = nvnCommandBufferClearColor(r,{0,0,0,1});
    if (rc == NX_MLN_OK) rc = nvnCommandBufferBindProgram(r,program);
    if (rc == NX_MLN_OK) rc = nvnCommandBufferBindVertexBuffer(r,vertices);
    if (rc == NX_MLN_OK) rc = nvnCommandBufferDrawArrays(r,NX_MLN_TRIANGLES,0,3);
    if (rc == NX_MLN_OK) rc = nvnCommandBufferEndRecording(r,out);
    if (rc != NX_MLN_OK) cancelRecording(r);
    auto closed = nvnCommandBufferFinalize(r);
    return rc == NX_MLN_OK ? closed : rc;
}
```

The finished list retains its device identity and can be replayed.
Submitting it to another device is rejected before any draw. Release
the list with `reset()` before finalizing the device. Older low-level
`CommandBuffer` callers supply their own compatible backend and resources.

## Boundaries

- Choose one named color target and optional depth target. Set or clear
  attachments before the first draw. A change after that needs a new
  pass. The depth clear accepts a zero stencil mask. Stencil writes are
  unsupported.
- The recorder copies uniform bytes on bind or update. Further changes
  affect only later draws. The batch bind replaces all uniforms and keeps
  other resources, rejecting colliding bindings. A draw accepts up to 64
  scalar slots across sets 0 and 1, subject to the device's limits.
- For combined images, separate images or samplers, read-only storage
  images and read-only storage buffers, the host supplies resource keys.
  Image and sampler keys include a generation. Map a
  [descriptor snapshot](descriptors.md) to a key in the host's resource
  provider. Keep that snapshot alive until all users retire. A storage
  range uses a nonzero logical address, a length and optional power-of-two
  alignment. The recorder never dereferences a storage address.
- On the native backend install an `NxMlnResourceProvider` with
  `nx_mln_set_resource_provider` before submitting non-uniform resources.
  It must resolve the exact recorded generation, supply an appropriate
  layout and retain its leases through completion. Unknown or stale keys
  must fail. The null backend checks command structure only.
- A barrier before the first draw belongs to the pass. A later barrier
  must be followed by another draw. Empty lists and trailing barriers are
  rejected. Cancel a failed recording before reuse.

## Dynamic lookup

```cpp
#include <nvn2maleoon/api.hpp>

nvn2maleoon::Status readLimit(const nvn2maleoon::api::Device& device, uint32_t& limit) {
    using namespace nvn2maleoon::api;
    EntryPoint p;
    auto rc = nvnDeviceGetProcAddress(device,"nvnDeviceGetInteger",p);
    if (rc != NX_MLN_OK) return rc;
    auto get = p.get<decltype(nvnDeviceGetInteger)>();
    return get ? get(device,DeviceLimit::VertexAttributes,limit) : NX_MLN_BAD_STATE;
}
```

Use the lookup table from the same linked C++ library. A mismatched
signature yields a null function pointer. The table contains only
implemented source functions. Never cast these addresses to foreign
binary entry points.

## 接入范围

本库按一次绘制通道录制，支持一个颜色目标和一个可选深度目标。首笔绘制之后换目标要另开通道。常量按次复制，其他资源需要宿主将有效的描述符快照转换为带代次的资源键，并通过原生资源回调兑现。宿主需要保留程序、顶点、索引及绑定资源直到最后一笔提交结束。超时后等待原票号，不重复提交。
