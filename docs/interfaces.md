# Interface coverage / 接口覆盖

[所有 739 项 / All 739 names](interfaces.csv) · [Public API](../include/nvn2maleoon/api.hpp) · [Verification](validation.md)

## 怎么看这张表

**只看本库能直接调用哪些函数，请筛选 `standalone` 列。** 该列给出头文件名，值为 `absent` 的接口不会被注册。函数采用本库的 C++17 类型，位于 `nvn2maleoon::api`。名称相同只表示对应同一种操作，参数、默认值、支持范围和对象布局须按本库头文件和各模块说明接入。

| 模块 | 本库函数 | 历史观察中也出现过 | 作用 |
| --- | ---: | ---: | --- |
| [device](../include/nvn2maleoon/device.hpp) | 8 | 5 | 设备上下文、限制查询和类型安全的名字查找 |
| [memory](memory.md) | 46 | 26 | 宿主映射、缓冲区视图、缓存维护与事件 |
| [state](state.md) | 83 | 31 | 光栅与顶点状态记录、查询、提交前检查 |
| [texture](texture.md) | 70 | 28 | 线性纹理布局、子区域读写、层与视图 |
| [sampler](sampler.md) | 40 | 19 | 采样参数和不可变的描述符快照 |
| [descriptors](descriptors.md) | 23 | 5 | 纹理池、采样器池、登记及过期句柄检查 |
| [program](program.md) | 11 | 6 | 顶点和片元阶段程序、替换和退役 |
| [recording](recording.md) | 37 | 26 | 目标、绑定、屏障和绘制命令 |
| [queue](queue.md) | 18 | 12 | 提交、超时、完成状态与同步 |
| [window](window.md) | 36 | 10 | 目标获取和宿主呈现回调 |
| **合计** | **372** | **168** | 每个注册名都有独立的成功调用记录 |

此前的集成工程记录了 206 个曾经调用过的名字，其中 168 个已有本库的源级入口。筛选 `previous_trace=seen` 且 `standalone=absent` 可以看到其余 38 个。缺口包括虚拟内存池、部分命令内存管理、延迟执行和设备特定查询。另有一些状态可以保存、读取或交给宿主，但原生绘制只接受能准确映射的配置。

### 证据来源

- `name` 和 `family` 来自[两份公开名单](../THIRD_PARTY_NOTICES.md)的共同拼写，按字母排序。行号没有绑定含义。参考范围限定为这 739 项。
- `standalone` 对应当前独立库。运行检查程序会把公开声明、查找表及测试实际成功调用的名字逐一核对。测试通过的范围由断言决定。
- `integration_registration` 仅记录旧集成工程一次构建的注册情况。两个目标文件的登记项与生成源码对照得到 547 个函数体、3 个空操作、189 个缺失。这个数字包含空函数体。
- `previous_review` 记录历史代码审查，312 个未标限制的函数体，147 个固定结果、受限或回放有缺口，90 个无效果或仅诊断，190 个缺失或会终止。此列保留旧结论，不随新库实现变化。
- `function_text` 比较两个集成快照中去掉注释并归一化空白后的前端函数体。有 10 个函数体发生变化。相同的函数体仍可能调用发生变化的下游代码。
- `previous_trace` 仅记录历史窗口是否见过该名字。206 个见过的名字中有 146 个未标限制、50 个有限制、10 个无效果或仅诊断。是否调用过和输出是否正确分别判断。

## Reading the matrix

Use **standalone** for this release. Each nonempty module name other than
`absent` points to `include/nvn2maleoon/<module>.hpp`. The suffixes are
source-level C++ operations. The library uses its own signatures, resource
ownership rules and supported parameter ranges. A matching name alone
does not establish ABI compatibility or full behavior on a physical GPU.

| Column | Meaning |
| --- | --- |
| `integration_registration` | Historical integrated build. `function` includes empty bodies. `noop` denotes the no-op list. `absent` means no registered implementation. |
| `previous_review` | Historical static review. `body` means no specific limitation was recorded. `limited`, `fixed`, `replay-limited` and `replay-gap` identify restrictions. `empty`, `diagnostic`, `noop`, `fatal` and `absent` flag missing useful behavior. |
| `function_text` | Comparison of the two historical integrated front ends. `same` and `changed` describe normalized bodies only. `na` means there was no body. |
| `previous_trace` | `seen` denotes a call in a limited historical observation window. `unknown` makes no claim about other runs. |
| `standalone` | Only this column describes which functions this project exports through source lookup. |

The historical columns are a fixed summary for migration planning. The
repository does not distribute the integrated application, its ABI,
traces, runtime assets or an executable that reproduces the earlier
observation. Only the independent implementation and its synthetic checks
can be rebuilt here.

## Recheck the release

Run the [host build](../README.md#build-on-a-pc), then point the checker at
the directory containing the test executables. Use `build/Release` for a
multi-configuration Release build.

```sh
python -I -B tools/check_interfaces.py --bin build
```

The test driver requires exact set equality. Registry lookups alone do not
count as successful invocations of the returned functions. Missing calls,
duplicate names, stale generated files or a changed reference set fail the
check. To register a new implementation, add a declaration and behavior
tests, then run `python -I -B tools/check_interfaces.py --write` and inspect
the diff. The generator preserves the historical columns.
