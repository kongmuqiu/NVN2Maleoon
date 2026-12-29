# Third-party notices / 第三方说明

The C++ backend and the synthetic programs in this repository are distributed under the [MIT license](LICENSE). The project builds on the NVN2Maleoon contributors' standalone graphics adapter. The public command types describe this library's own interface.

| External dependency | Use | Distribution |
| --- | --- | --- |
| Maleoon C headers and system driver | Optional native build and device execution | Supplied by the integrator. No vendor headers or system libraries are bundled. |
| [glslang](https://github.com/KhronosGroup/glslang) and [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) | Optional regeneration and validation of the project's own shaders | External build tools. |
| CMake and a C++17 compiler | Build and tests | External build tools. |

The [MaleoonRHI project](https://gitcode.com/OHGameRenderPipeline/MaleoonRHI) is a public reference for the native API. This library consumes the C declarations through an external include path. It does not link against the RHI implementation.

The project is independent and is not endorsed by Nintendo, Huawei, or the owners of the referenced technologies. Names and trademarks belong to their respective owners.

本项目自写源级接口、原生适配和合成测试。下方列明用于对照的公开接口名字的来源。集成者需要单独提供有权使用的马良头文件，设备运行需要系统驱动。本项目独立开发，未获相关厂商背书。

## Public method names / 公开接口名字

The [interface matrix](docs/interfaces.csv) compares the spellings shared by
[the NX2Harmony reference list](https://github.com/kongmuqiu/NX2Harmony/blob/478af835ecf6f8b3bd2298626dfa163ff8c2c0da/backends/KSA/native-harmonyos/overlay/third_party/d2r_gfx/gfx/nvn/names.txt) and
[the nxnative reference list](https://github.com/seedds/nxnative/blob/1c623e9c0174acbdc438ee3a337d1b4901fc2dde/dm/gfx/nvn/names.txt).
Only the public identifier spellings are used. The alphabetical matrix,
C++ source signatures, state representations, implementations and tests are
maintained here. The lookup table is generated from our headers. This
project does not ship a vendor interface header, object layout table,
entry-point indices, original front-end code or a device capability dump.

以下为对照表涉及的上游许可声明。接口按名称排序，公开函数表从本仓库的头文件生成。

```text
MIT License

Copyright (c) 2026 NX2Harmony contributors
Copyright (c) 2026 jhaizhou
Copyright (c) 2026 MacNativeGames contributors
Copyright (c) 2026 nxnative contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
