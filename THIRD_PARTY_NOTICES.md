# Third-party notices / 第三方说明

The C++ backend and the synthetic programs in this repository are distributed under the [MIT license](LICENSE). The project builds on the NVN2Maleoon contributors' standalone graphics adapter. The public command types describe this library's own interface.

| External dependency | Use | Distribution |
| --- | --- | --- |
| Maleoon C headers and system driver | Optional native build and device execution | Supplied by the integrator. No vendor headers or system libraries are bundled. |
| [glslang](https://github.com/KhronosGroup/glslang) and [SPIRV-Tools](https://github.com/KhronosGroup/SPIRV-Tools) | Optional regeneration and validation of the project's own shaders | External build tools. |
| CMake and a C++17 compiler | Build and tests | External build tools. |

The [MaleoonRHI project](https://gitcode.com/OHGameRenderPipeline/MaleoonRHI) is a public reference for the native API. This library consumes the C declarations through an external include path. It does not link against the RHI implementation.

The project is independent and is not endorsed by Nintendo, Huawei, or the owners of the referenced technologies. Names and trademarks belong to their respective owners.

仓库只包含本项目的实现和自写测试程序。原生构建需要集成者另行提供有权使用的马良 C 头文件，设备运行需要系统驱动。着色器生成和校验工具也由开发者自行提供。项目独立开发，未获相关厂商背书。
