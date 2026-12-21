<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 渲染图的声明、准备与提交

链接 `granit::render_graph`。公共类型位于 [graph.h](../../include/granit/render_graph/graph.h)
的 `granit::render_graph`。可运行的[清零与回读示例](../../examples/headless/graph_minimal.cpp)
用两个通道演示资源版本和副作用。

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
