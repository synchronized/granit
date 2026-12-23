<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 渲染图的声明、准备与提交

链接 `granit::render_graph`。公共类型位于 [graph.h](../../include/granit/render_graph/graph.h)
的 `granit::render_graph`。可运行的[清零与回读示例](../../examples/headless/graph_minimal.cpp)
用两个通道演示资源版本和副作用。

绘制输入按组号从 0 连续排列。`opaque_draw::inputs` 使用 `draw_bindings`，
可直接传单组引用、用 `{view, material}` 指定两组，或从引用数组的 span 显式构造。
`recorder::draw_color` 接收 `gpu::render_bindings`，录制时复制引用序列。
调用方保活资源到编码完成，编码成功后由命令保活。组内仅允许图外不可变输入。

## 定义与编译

- `builder` 在单线程构建。读取可引用已有版本，`write` 只能从当前末版派生后继。
  同一通道对同一槽只声明一次，读改写使用 `write_mode::preserve`。录制时使用返回的新版本。
- `record` 按值保存数据和函数。捕获的指针、视图和引用仍由调用方保活至最后一次录制。
  回调串行执行，禁止重入。实际访问必须符合声明。
- `output` 保留资源末版，`side_effect` 保留回读等外部效果。`after` 只约束顺序，
  无法防止通道被裁剪。`std::move(builder).finish()` 成功后原构建器失效。
- `graph::compile()` 检查依赖和环，生成不可变的 `compiled_plan`。
  `pass_decisions()` 按定义顺序解释保留或裁剪，检查结果借用至计划释放。
  见[定义测试](../../tests/unit/render_graph/definition_test.cpp)和[编译测试](../../tests/unit/render_graph/compile_test.cpp)。

只需要执行计划时用 `std::move(builder).compile()` 一次冻结并编译。冻结失败可以修正构建器。
冻结成功会消耗构建器，即使随后发现循环也不会恢复。需要保留定义时仍用 `finish()`。

### 清零与回读

以下调用沿用[无窗口示例](../../examples/headless/host.h)的 `get` 检查结果。

```cpp
rg::builder graph;
auto data = get(graph.create_buffer("data", 16,
    gpu::buffer_usage::copy_dst | gpu::buffer_usage::copy_src));
auto ready = get(graph.clear_buffer("clear", data, {4, 8}));
auto download = get(graph.read_buffer("read", ready, {4, 8}));
auto plan = get(std::move(graph).compile());
```

- `clear_buffer` 和 `clear_texture` 新增丢弃写通道，返回覆盖指定范围的后继版本。
  缓冲区偏移和非零长度按 4 字节对齐。纹理传入 mip 和层号，均默认 0，清零要求颜色附件。
- `read_buffer` 和 `read_texture` 声明读取并自动保留副作用，返回可供 `observe` 或 `after`
  使用的通道。输入需要 `copy_src`。每批只允许一次回读，重复回读在录制阶段失败。
  数据从已接纳的[提交回执](gpu.md#提交回执)的 `download` 取得。
- 上述调用失败不保留新通道或写版本。需要组合多项访问时使用 `add_pass` 和 `record`。

### 定位失败

```cpp
rg::diagnostic where;
auto plan = std::move(graph).compile(&where);
if (!plan)
  report(plan.error(), where.pass_name, where.cycle); // 宿主记录
```

诊断可选，错误码仍从返回结果读取。调用前清空旧内容，返回的名称由诊断对象持有。
无法确定位置时对应字段为空。并发编译时每次调用使用独立的诊断对象。

| 调用 | 可定位的信息 |
|---|---|
| `finish(&where)` | 未声明任何访问的第一个通道 |
| `compile(&where)` | `cycle` 按依赖方向列出一条闭环，首尾同名，排除仅受环阻塞的下游通道 |
| `plan.validate_recording(&where)` | 缺少回调、录制失败的通道，越界访问或未完整写入时的资源 |
| `execution.begin(device, inputs, budget, &where)` | 导入槽、超预算资源或通道，以及实际录制时的失败位置 |

`validate_recording` 会运行回调。只想诊断本批执行时直接向 `begin` 传入诊断对象。
若计划没有可执行操作，检查 `order()` 和 `pass_decisions()`，确认通道有输出或副作用。

## 执行与恢复

`execution` 绑定一个计划，在设备线程串行使用。每个对象同时只准备一批工作。

| 调用 | 必须检查的结果 |
|---|---|
| `begin(device, inputs, budget)` | 检查导入是否完整、兼容、无别名。仅复制借用身份，宿主保活外部资源至接纳或放弃 |
| `poll(device)` | 先检查错误。成功值为 `false` 时继续推进实例，`true` 时才可提交。准备失败会丢弃本批 |
| `submit(device)` | 外层失败是图执行错误，成功值仍需检查 [GPU 提交回执](gpu.md#提交回执) |
| `submit(device, image)` | 呈现通道在准备就绪后借用匹配尺寸和格式的取得图像，宿主负责呈现或取消 |
| `reset()` | 放弃准备、缓存和分配记录，已接纳的提交继续执行 |

`poll` 不推进实例。收到 `rejected_reusable` 时解决拒绝原因后才可重试原批次，
已编码的呈现命令不能换用另一张图像。提交后需要观察结果时保存回执。
见[运行时测试](../../tests/unit/gpu/mock/graph.inc)。

构造执行对象时传入 `allocation_tracking::enabled` 可开启跟踪。`allocations()` 只描述最近通过导入和队列
预检的批次，未开启时为空。数组借用至下一次修改，名称借用自计划。
分配成功不能证明提交成功。
