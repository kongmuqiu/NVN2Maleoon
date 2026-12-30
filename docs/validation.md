# What has been verified / 验证范围

## 0.2.1 allocation checks / 分配上限检查

The [graphics test](../tests/engine_pass_model.inl) uses a synthetic device
that requires 256 bytes for a 9 × 7 RGBA8 image with 252 bytes of pixels.

| Device limit in bytes | Expected result |
| --- | --- |
| 251 | Reject before creating an image. |
| 252 or 255 | Release the temporary image before allocating memory. |
| 256 or 257 | Allocate once and return distinct UNORM and sRGB views. |

The test also forces the second view to fail. The caller receives no image
and the number of live objects returns to its initial value in every case.
Linux passed all 14 tests with GCC and with Clang under ASan and UBSan.
Windows passed the 12 portable tests. The native library cross-compiled
for HarmonyOS ARM64. This patch has no new on-device results.

本次用主机模拟驱动复现了 252 字节像素对齐后需要 256 字节的情形，覆盖五个上限值及第二个视图创建失败时的清理。鸿蒙 ARM64 通过交叉编译。以下真机记录来自 0.2.0。

## 0.2.0 interface and device checks / 接口与真机验证

The source for the 0.2.0 interface tests is included in this repository.
The standalone library was built separately and exercised by a private
HarmonyOS test host. The host supplied the native device, queue, system
function resolver and test window. Only synthetic inputs were used in
these checks.

| Check | Evidence | Boundary |
| --- | --- | --- |
| Name and type lookup | 372 source functions, exact pointer type checks, unknown names rejected | C++17 source API |
| Host behavior | 372 functions each returned success at least once in the behavior tests | Includes configuration and callback tests |
| Independent call count | 2,627 function entries, 1,886 successful returns across the same ten suites | Counts include internal calls and intentional negative cases |
| Windows host | MSVC Release, 12/12 CTest entries passed | No GPU headers needed |
| Linux host | GCC Release and Clang with address and undefined behavior sanitizers, 14/14 passed with the native option enabled | Graphics and compute model tests run against synthetic device functions |
| HarmonyOS ARM64 | The ten source suites ran inside the device process. The union of passing names matched the registry, 372/372 | Host-side behavior on the phone CPU |
| Native graphics | Two submissions, three draws, 128 RGBA8 pixels and 128 D32 values compared, zero differences and zero guard errors | A small offscreen image on the system Maleoon driver |
| Native compute | Two dispatches, 329 active writes and 1,088 words compared, zero differences and zero guard errors | A separate storage-buffer add-one kernel |

The independent host count used separate builds for LLVM function-entry
counts and return-value observations. The per-function totals matched.
See [the fixed 0.2.0 results](host-calls-v0.2.0.csv). The CSV contains only
names and aggregated counts. The tests primarily check state transitions,
boundaries, retry behavior, ownership and specified outputs. The counts
do not measure completeness against another implementation.

The [graphics exercise](../tests/engine_pass_probe.h) passes through the
public program, command, queue and fence APIs. It draws into one color
and one depth attachment, reuses them in a second pass and checks old
versions are rejected. The [compute test](../tests/compute.cpp) contains
the self-authored test module. The device host used that module with
system buffers. The test host also reported a successful window submission after checking
8,192 pixels in its own two-frame sample. Screen inspection found that a
one-shot window could still go blank after the host closed the presentation
session. A successful submission alone cannot verify visible output.
The test host now retains the surface through three native display callbacks.
Screen checks after relaunch confirmed that the sample stayed visible.
Native display integration remains host-owned.

## Reproducing host checks

1. Follow the [build instructions](../README.md#build-on-a-pc). Add the
   native option for the two function-table tests.
2. Run `ctest --test-dir build -C Release --output-on-failure`.
3. Run `python -I -B tools/check_interfaces.py --bin build` with Python 3.
   For a multi-configuration generator point to `build/Release`.
4. To inspect one suite, run its executable with `--list`, for example
   `build/nvn_recording_test --list`. Only successful calls are collected.
   The [registry test](../tests/registry.cpp) checks pointer identity and
   reports its own calls rather than claiming every lookup as execution.

## Reproducing the native sample

A host with authorized Maleoon headers and a real system device can
include `tests/engine_pass_probe.h`, construct
`nvnm_engine_pass_probe::Run`, and pass its native handles to `start`.
Call `advance` on the same thread, preserving the object and the
outstanding ticket across timeouts. Check the counters above and call
`close` before releasing the device. See [compute](compute.md) for the
separate dispatch contract. Keep any dynamically loaded module alive
until all workers that used its runtime and their thread-exit handlers
have finished. Closing a test module on a pooled worker while the worker
still has registered destructors caused a delayed failure during testing.
The validation host now retains one reference for its process lifetime.
The hardware test host and binaries are outside this
source distribution.

## 0.2.0 中文说明

372 项指本库提供的 C++ 源级函数。Windows 和 Linux 上做了逐项行为测试，并独立核对了函数进入次数和返回值。手机上也运行了同一组源级测试，包含在 CPU 上完成的参数检查、对象管理、状态转换和回调测试。

真机图形和计算另行验收。系统原生 Mln 路径完成了两轮绘制提交和两次计算派发，全部颜色、深度、数值和保护区检查通过。测试壳另做了两帧窗口检查，共校验 8,192 个像素，窗口提交返回成功。但一轮提交后立即关闭呈现会话时，曾在屏幕上看到黑底。测试壳改为在三次原生显示回调后再释放窗口，重新启动后已核对屏幕上的合成图案。窗口是否实际显示需由宿主单独核实，不能只看提交返回值。

这组结果不能证明 372 个入口都有对应的硬件命令、任意应用可以直接加载、完整二进制接口兼容，或某款游戏达到特定帧率。对照时请以[接口表的各列定义](interfaces.md)为准。
