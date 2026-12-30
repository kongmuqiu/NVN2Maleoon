# NVN2Maleoon

**将宿主解码的 NVN 操作提交到鸿蒙原生马良 API。**

**A C++17 graphics and compute backend for decoded NVN operations on HarmonyOS.**

[中文](#中文) · [English](#english) · [接口清单 / Matrix](docs/interfaces.csv) · [测试结果 / Validation](docs/validation.md) · [MIT](LICENSE)

## 中文

这是面向移植开发者的独立源码库。图形路径由本项目直接建立 Mln 程序、对象组和调度图，通过系统队列提交，按时间线确认完成。原生路径不依赖 Vulkan、MaleoonVK 或 GLES。

**0.2.1 提供 372 个可按名称查询的 C++ 源级接口。** 详见[分模块统计](docs/interfaces.md)和[逐项测试记录](docs/host-calls-v0.2.0.csv)。参考名单共 739 项，其中 367 项在独立库中尚未实现，查询这些名字会明确返回不支持。

```text
宿主解码 NVN 操作
   └─ api::Recorder → CommandBuffer → api::Queue
                                      ├─ MaleoonBackend → Mln 图形队列
                                      └─ NullBackend    → 主机命令校验
宿主提供计算程序和存储区间 → dispatchCompute → Mln 计算提交
```

| 接入步骤 | 文档 |
| --- | --- |
| 选择接口，处理不支持的调用 | [公共头文件](include/nvn2maleoon/api.hpp) · [名字查找与录制示例](docs/recording.md) |
| 管理内存和图形资源 | [内存池](docs/memory.md) · [纹理和视图](docs/texture.md) · [采样器](docs/sampler.md) · [描述符池](docs/descriptors.md) |
| 创建程序，配置光栅和顶点状态 | [着色程序](docs/program.md) · [图形状态](docs/state.md) |
| 提交、等待、呈现 | [队列与同步](docs/queue.md) · [宿主窗口回调](docs/window.md) |
| 接入原生设备 | [图形](docs/graphics.md) · [计算](docs/compute.md) · [原生图形自检](tests/engine_pass_probe.h) |

**边界**　接口采用本库定义的 C++ 参数、对象、资源引用和状态值。宿主负责原始调用解码、提供已验证的 SPIR-V、设备和队列、资源回调、窗口及最终呈现。本库不提供主机二进制 ABI、游戏程序、着色器翻译器、厂商 SDK 或安装器。

普通电脑可直接用下方的 [PC 构建命令](#build-on-a-pc)测试。鸿蒙构建另需包含 `maleoon/maleoon.h` 的外部目录和相应工具链。请优先查看[验证范围](docs/validation.md)，其中分别列出了源级接口测试、真实 GPU 输出与窗口校验。

欢迎提交问题和 PR。请附自写的最小复现，见[贡献指南](CONTRIBUTING.md)、[更新记录](CHANGELOG.md)和[第三方说明](THIRD_PARTY_NOTICES.md)。

## English

NVN2Maleoon accepts decoded graphics operations and uses native Maleoon
device functions to build and submit graphics and compute work. The
project includes an independent command recorder, resource models, a
host validation backend and source-level queue and presentation APIs.

Version 0.2.1 exposes **372 typed C++ functions** from a reference set of
739 names. Use the [interface matrix](docs/interfaces.md) to distinguish
the public implementation from historical integration data. Entries
marked `absent` are excluded from lookup. The host supplies the original
call decoder, verified shader programs, device, queue, resource callbacks
and surface integration. There is no binary-compatible console ABI.

### Build on a PC

Use CMake 3.16 or newer and a C++17 compiler. The default build needs no
GPU headers. Python 3 enables the extra registry and coverage checks.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel 2
ctest --test-dir build -C Release --output-on-failure
```

Start with the [recording example](docs/recording.md). The source library
target is `NVN2Maleoon::commands`. Link `NVN2Maleoon::native` for graphics
or compute submission to a system device.

### Build the native backend

Provide an external include directory containing `maleoon/maleoon.h`.
The host supplies the procedure resolver. On a PC the native tests
exercise the same backend through synthetic device functions.

```sh
cmake -S . -B build-native -DCMAKE_BUILD_TYPE=Release -DNVN2MALEOON_NATIVE=ON -DMALEOON_INCLUDE_DIR=/path/to/include
cmake --build build-native --config Release --parallel 2
ctest --test-dir build-native -C Release --output-on-failure
```

For HarmonyOS ARM64 add your [toolchain and cross-compilation settings](docs/graphics.md).
The [compute contract](docs/compute.md) describes direct dispatch and
storage buffer ownership. See [validation](docs/validation.md) for the
hardware sample and [contributing](CONTRIBUTING.md) for test requirements.

This independent project is not affiliated with or endorsed by Nintendo
or Huawei. All product names belong to their respective owners.
