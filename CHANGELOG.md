# Changelog / 更新记录

## 0.2.1

- The native backend now checks the driver's padded allocation size against the image format limit before allocating memory for a sampleable blit target.
- Added [boundary and cleanup tests](docs/validation.md) for the UNORM and sRGB views. The 372 source interfaces are unchanged.

原生后端为可采样的图像拷贝目标申请内存前，会复核驱动返回的实际字节数。即使像素数据符合上限，对齐后超限也会返回不支持。新增临界值和第二个视图创建失败时的资源回收测试。372 个源级接口保持不变。

## 0.2.0

- Added 372 C++17 source functions and a typed lookup table generated from the public headers. The [739-name matrix](docs/interfaces.md) distinguishes previous observations and current availability.
- Added checked memory ranges, CPU event words, texture views and transfers, sampler and descriptor snapshots, program lifetimes, graphics state, scoped recording, queue completion and host window callbacks.
- Added read-only image, sampler and storage references. The host supplies a resource provider and the exact resource generation.
- Rejected mismatched devices and guarded callback lifetimes. Added explicit dependencies for localized Windows compiler output with Ninja.
- Exercised the source API on Windows, Linux and HarmonyOS ARM64, including the public graphics recording path on a native system device. [Validation details](docs/validation.md).

新增 372 个具名 C++ 接口，附 739 项对照表和逐项调用记录。设备、内存、纹理、采样器、描述符、着色程序、绘制录制、队列及宿主窗口回调可单独测试。修复了跨设备误提交和缓存回调期间的对象释放问题。首版的低层命令入口仍可用，C++ 布局有变动，请重新编译使用本库的目标。

## 0.1.0

First standalone source release of NVN2Maleoon.

- Typed command recording, vertex and index bindings, per-draw uniform snapshots, raster state and barriers.
- Native Maleoon graphics submission with retained color and depth targets and timeline-checked completion.
- Direct compute dispatch with explicit storage ranges and one outstanding ticket per session.
- A CPU-only command backend and synthetic native function-table tests.

首个独立源码版本。包含命令录制、顶点与索引绑定、逐次绘制的常量快照、光栅状态、屏障、原生马良图形提交、颜色与深度附件留用、时间线完成检查和存储缓冲区计算派发。附带无需设备的命令测试及原生函数表模型。
