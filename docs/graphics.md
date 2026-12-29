# Integrating the graphics backend / 图形后端接入

## Host contract

The host resolves the native Maleoon API, creates a device and a graphics queue, and owns the window. Keep both native handles alive until the renderer has closed. Serialize access to the queue across the renderer, any compute sessions and other submitters. Each renderer has a single recording owner and at most one pending graphics submission.

Use [the command buffer](../include/nvn2maleoon/commands.hpp) for decoded state. The backend has no dependency on the original command recorder or an application registry.

| Host operation | Library operation |
| --- | --- |
| Create the renderer | `nx_mln_open` or `nx_mln_open_ex` |
| Register a program | Supply validated vertex and fragment SPIR-V with entry point `main` through `nx_mln_program` |
| Upload a vertex or index stream | `nx_mln_buffer`, then `nx_mln_upload` |
| Select color, depth and load actions | `beginRecording` with a named `NxMlnTargetPass` |
| Bind resources | `bindProgram`, `bindVertexBuffer`, `bindIndexBuffer` |
| Set viewport, scissor, blend or depth state | `setRasterState` |
| Issue a draw | `drawArrays` or `drawElements` |
| Order writes before later reads | `barrier` between draws |
| Submit once | `endRecording`, then `submit` |
| Wait for completion | `wait` with the returned ticket |
| Release owned resources | `nx_mln_release`, then `nx_mln_close` |

### Minimal submission

This function accepts a registered program without descriptor sets and a vertex buffer containing three `NxMlnVertex` elements. The target serial is local to this renderer. The default layout is XY plus RGBA, stored as six floats per vertex.

```cpp
#include <nvn2maleoon/commands.hpp>

NxMlnStatus recordTriangle(NxMlnRenderer* renderer, NxMlnId program,
                           NxMlnId vertices, uint64_t& ticket) {
    ticket = 0;
    nvn2maleoon::MaleoonBackend backend(renderer);
    nvn2maleoon::CommandBuffer list;
    NxMlnTargetPass target{};
    target.color = 1;
    target.width = 640;
    target.height = 360;
    target.flags = NX_MLN_TARGET_CLEAR;
    target.clear[3] = 1.f;
    auto rc = list.beginRecording(target);
    if (rc == NX_MLN_OK) rc = list.bindProgram(program);
    if (rc == NX_MLN_OK) rc = list.bindVertexBuffer(vertices);
    if (rc == NX_MLN_OK) rc = list.drawArrays(0, 3);
    if (rc == NX_MLN_OK) rc = list.endRecording();
    if (rc == NX_MLN_OK) rc = list.submit(backend, ticket);
    return rc;
}
```

After a successful submission, keep the ticket in the owner and call `nx_mln_wait(renderer, ticket, timeoutNs)`. Retry a timeout with the **same ticket**. Read or present the image only after successful completion. A pending layout transition can be joined through `nx_mln_target_transition_wait`. A device loss or a failed writeback is terminal for that work. A failed native recording is cancelled before the command buffer returns an error.

The [full two-pass example](../tests/engine_pass_probe.h) registers shaders and a vertex buffer, stages three uniform blocks, clears two attachments, loads them again and verifies every output pixel. [The test harness](../tests/engine_pass_model.inl) supplies synthetic device functions for CPU-only testing.

### Current limits

- Use one named color target per recording, with optional D32 depth. A LOAD needs a completed image or a host-provided initial image.
- The command facade takes one interleaved vertex stream and optional indices. Offsets are in bytes. The first vertex or index is in elements.
- The low-level recorder accepts scalar uniform bindings and read-only provider references in ascending set and binding order. Register the layout before creating the program. Buffer handles remain borrowed. The low-level provider interface for other resource types is in [nx_mln_bindings.h](../native/nx_mln_bindings.h).
- Keep the command buffer immutable during submission. Reset it before starting a new recording. A failed draw invalidates the recording.
- The null backend checks commands and counts submissions. It produces no pixels. Neither host test suite measures a physical GPU.

## HarmonyOS ARM64

Set the external paths for your development environment. `OHOS_NATIVE` points at the SDK's native toolchain directory and `MALEOON_INCLUDE_DIR` at an independent header root.

```sh
cmake -S . -B build-ohos -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$OHOS_NATIVE/build/cmake/ohos.toolchain.cmake" \
  -DOHOS_ARCH=arm64-v8a -DOHOS_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
  -DNVN2MALEOON_NATIVE=ON -DMALEOON_INCLUDE_DIR="$MALEOON_INCLUDE_DIR" \
  -DBUILD_TESTING=OFF
cmake --build build-ohos --parallel 2
```

The static libraries are `libnvn_commands.a` and `libnvn_maleoon.a`. With CMake, linking `NVN2Maleoon::native` carries the command library automatically. The [compute component](compute.md) also uses the supplied native device.

## 中文说明

宿主负责设备、队列、调用解码、着色器准备和最终呈现。向命令缓冲提交程序、顶点及索引句柄时，宿主仍拥有资源。每笔绘制会复制常量数据。一个渲染器同一时刻只允许一笔在途图形提交，相关资源必须保持有效直到时间线确认完成。

首次绘制请显式清除附件。后续需要保留内容时使用相同的颜色与深度标识。缓冲区偏移量使用字节，绘制起点使用元素编号。等待超时请保留原票号，继续等待同一笔工作。示例代码在本页上方，完整的两阶段验证可参考 [engine_pass_probe.h](../tests/engine_pass_probe.h)。
