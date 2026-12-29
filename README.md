# NVN2Maleoon

**A C++17 backend for NVN-style graphics commands on HarmonyOS, using the native Maleoon API.**

**面向鸿蒙的 C++17 图形后端，将宿主已经解码的 NVN 绘制命令提交到原生马良 API。**

[English](#english) · [中文](#中文) · [Graphics](docs/graphics.md) · [Compute](docs/compute.md) · [MIT](LICENSE)

## English

This is an early, source-only release for developers integrating a renderer. A host records typed draws, supplies resource handles and validated SPIR-V, and provides the system device, queue and procedure resolver. NVN2Maleoon builds native Mln object groups and data graphs, submits them and checks GPU completion through timelines.

```text
Host adapter for NVN calls
   └─ CommandBuffer ─┬─ MaleoonBackend → native Mln graphics graphs → queue
                    └─ NullBackend    → CPU command validation
Host compute inputs ── openCompute → dispatchCompute → timeline wait
```

The public boundary is a typed command subset. The host owns decoding, the window and presentation. There is no binary-compatible console ABI, game loader, shader translator or installer here. The native path uses no Vulkan, MaleoonVK or GLES backend.

### What works

| Component | Scope |
| --- | --- |
| [Command recording](include/nvn2maleoon/commands.hpp) | Program, vertex and index bindings, draw arrays and elements, instances, raster state, frozen uniform bytes and ordered barriers |
| [Graphics](src/maleoon.cpp) | Named RGBA8 and D32 attachments, clear and load, native program creation, submission, checked waits and readback |
| [Compute](include/nvn2maleoon/compute.hpp) | Direct dispatch with explicit storage buffers in descriptor set zero |
| [Host tests](tests/) | Command state and retry rules, synthetic graphics and compute function tables, fault injection and lifetime checks |

### Build on a PC

Use CMake 3.16 or newer and a C++17 compiler. The default build is the command library and its null backend. It needs no phone or GPU headers.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 2
ctest --test-dir build -C Release --output-on-failure
```

### Build the native backend

Provide an external include directory containing `maleoon/maleoon.h`. The native loader lives in the host. The tests exercise the same library through synthetic device functions.

```sh
cmake -S . -B build-native -DCMAKE_BUILD_TYPE=Release -DNVN2MALEOON_NATIVE=ON -DMALEOON_INCLUDE_DIR=/path/to/include
cmake --build build-native --config Release --parallel 2
ctest --test-dir build-native -C Release --output-on-failure
```

For HarmonyOS ARM64, also supply your toolchain file and disable host tests. See [integration and cross-compilation](docs/graphics.md). Applications using CMake can link `NVN2Maleoon::native` or `NVN2Maleoon::commands`.

The standalone build has been tested on Windows and Linux for command recording, on Linux for the native function-table models, and cross-compiled for HarmonyOS ARM64. The standalone library still needs device-level validation. Host tests do not measure hardware performance.

## 中文

这是面向移植开发者的首个源码版本。宿主把已解码的 NVN 操作交给类型化命令接口，并提供资源句柄、经过验证的 SPIR-V、马良设备、队列和函数解析器。后端生成 Mln 对象组、数据图和调度图，提交后通过时间线检查完成状态。

| 模块 | 当前支持范围 |
| --- | --- |
| [命令录制](include/nvn2maleoon/commands.hpp) | 绑定程序、顶点与索引缓冲，普通与索引绘制、实例化、光栅状态、逐次绘制常量快照和屏障 |
| [图形后端](docs/graphics.md) | 颜色与深度附件、清除与保留、原生程序创建、提交、完成检查及读回 |
| [计算派发](docs/compute.md) | 使用第 0 组存储缓冲区直接派发计算任务 |
| [主机测试](tests/) | 无设备命令测试、合成图形和计算、超时与失败后资源释放 |

**接入范围**　宿主负责原始调用的解码、窗口和最终呈现。当前公开接口只覆盖上述子集，没有完整的主机二进制 ABI、游戏加载器、着色器转译器或安装程序。图形后端直接使用系统马良接口，不依赖 Vulkan、MaleoonVK 或 GLES。

**构建**　普通电脑可以直接使用上面的 [PC 构建命令](#build-on-a-pc)。要编译原生后端，使用[原生构建命令](#build-the-native-backend)并指定包含 `maleoon/maleoon.h` 的外部目录。开发者自行提供有权使用的头文件，仓库不分发厂商 SDK。

**验证范围**　命令层已在 Windows 和 Linux 测试，图形与计算后端已通过 Linux 函数表模型验证，鸿蒙 ARM64 交叉编译通过。独立库仍需真机验证，主机模型不能用于推算游戏帧率。

欢迎提交问题和 PR。请使用自写用例，见 [贡献指南](CONTRIBUTING.md)、[更新记录](CHANGELOG.md)和[第三方说明](THIRD_PARTY_NOTICES.md)。

This independent project has no affiliation with or endorsement from Nintendo or Huawei. All product names belong to their respective owners.
