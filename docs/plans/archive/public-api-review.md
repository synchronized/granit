<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 公共 API 使用侧评审

> 历史方案。以下内容保留当时的讨论和约束，当前工作见[活动清单](../implementation.md)。

[组件与链接方式](../../reference/modules.md) · [评审方法](../../design/public-api.md) ·
[实施任务](../implementation.md) · [编译核对](../../records/slang.md#公共头与命名基线)

P0–P7 使用侧走读已完成。各节区分现状、评审建议和未验证路径。
[原始走读](../../records/slang.md#通用渲染到跨模块消费)与[材质编辑验收](../../records/slang.md#材质数值批量编辑)分别记录。
这里只评审 Granit 独立使用路径。宿主负责窗口、事件循环、资产来源和发布策略。
[Slang 入口泛型](../../records/slang.md#宿主入口泛型特化)和
[设备重建](../../records/slang.md#着色器更新和设备重建)已在后续专题单独验证。

## 如何判定差异

以 Granit v0.269 的领域契约为基线，核对 v0.280 的同名领域设计及
`shared-public-api-naming-design-v0.280.md`。B01-D05 确认的
[名称与归属](../../design/architecture.md#公共命名与身份)和候选函数签名分开检查。
以下差异需要验证使用代价。仅有拼写差异时沿用现有公共入口。

| 来源 | 候选调用或目标 | 当前入口与判断 |
|---|---|---|
| GRO 资源所有权 | `device.create_buffer(desc)` 直接返回所有者 | `request_buffer` 返回请求，宿主推进后取值。沿用已确认的异步模型，检查退出时仍能排空。 |
| GFP 帧与呈现 | `try_acquire`、`present`、`request_reconfigure` | [现行呈现](../../design/gpu/presentation-api.md)另有回执和图像处置结果。需要据此决定保留、重试还是停止使用图像。 |
| GSC 场景同步 | 分项创建、更新、删除和发布 | `scene::replace` 全量替换，`apply` 批量增量，`publish` 单独交付快照。先验证单对象编辑是否易用。 |
| GMS 材质系统 v0.280 | `instance.apply(changes)` 一次混合修改 | `set` 编辑单个数值，`edit(changes)` 批量编辑数值。捕获资源时使用带设备的 `edit`。 |
| Shader Tools 仓内草案 | 单列 `diagnostic.h` | 现有 `diagnostic`、`build_error` 在 `source.h`。候选拆分不作为安装要求。 |

## 模块清单与验收问题

文件名相对 [include/granit](../../../include/granit)。本表按调用任务归类，覆盖源码树的
32 个 C++ 公共头。生成头、标准着色器源文件和第三方头另计。表中问题用于复核使用路径，
不据此推定缺少实现。

### P1 渲染图

入口为 [render_graph/graph.h](../../../include/granit/render_graph/graph.h)，见
[图定义与执行](../../design/rendering/render-graph.md)和[独立消费测试](../../../tests/regression/rendering/graph_case.h)。

| 编号 | 使用任务 | 当前边界与待核对问题 |
|---|---|---|
| P1.1 | 导入两个缓冲区，复制并回读 | 导入返回槽，临时资源返回版本。检查 `initial()`、`write` 返回的新版本、`record` 和 `output` 或 `side_effect` 能否连成一个最小示例。只声明访问不会执行复制。 |
| P1.2 | 下一帧换输入，复用计划 | `finish()` 消耗构建器。区分按批绑定的外部资源与固定导入纹理的保活，验证替换、别名、失效和预算不足后如何重新开始。 |
| P1.3 | 等待准备、重试提交或退出 | `execution::poll` 的等待和失败必须分支处理。`submit` 外层为图错误，内层为 GPU 回执。验证容量拒绝后安全重试、接纳不明后禁止重放、取消后继续排空。 |
| P1.4 | 将同一绘制流程接到窗口 | 说明何时取得图像、提交与呈现分别交付什么，以及尺寸变化后谁负责取消。对照[查看器](../../../examples/model_viewer/viewer.h)的窗口路径和离屏路径。 |

**P1 结论**　保留现有四个对象与分层错误。启动时处理声明和录制错误，跨帧保留
`execution`，提交回执决定是否允许重试。将等待和失败分开后，调用方无需访问内部状态。
[编译与回读验证](../../records/slang.md#渲染图使用侧评审)通过。窗口接纳后只重试呈现，
容量拒绝和接纳不明的处理已走读，未在本轮真实设备上强制触发这两种故障。

### P2 通用渲染数据

| 入口（`rendering/`） | 使用任务 | 待核对问题与证据 |
|---|---|---|
| `geometry.h`、`draw.h` | 交付缓冲区，建网格并生成绘制包 | `adopt` 转移所有权后，调用方何时能释放网格、流和实例数据。核对[几何与批次](../../design/rendering/render-scene.md)的失败和跨设备路径。 |
| `scene.h` | 更新对象、发布快照、两个视图消费 | 分开处理同步点、快照容量和过期对象。视图关闭时终止[驻留需求反馈](../../design/integration/streaming.md)，资源加载由宿主决定。见[场景测试](../../../tests/unit/rendering/scene_test.cpp)。 |
| `material.h` | 编辑、准备、发布、迁移 | 核对数值批量失败、撤回晚到候选、清除最后一项设备资源后换设备。保留已验的[跨 Program 映射](../../records/shader-tools.md#跨-program-材质映射与管线复用)，单独复审 [edit 与当前快照](../../../tests/regression/rendering/material_case.h)。 |

**P2 结论**　已调整材质数值编辑。保留几何、场景和绘制列表的分工。

- `geometry_buffer::adopt` 成功后由共享几何接管缓冲区，校验失败时原所有者仍可用。
  `geometry::create` 和 `mesh::create` 分别检查顶点解释和图元范围。保留两步，
  避免把顶点格式、拓扑和材质槽的错误混在一起。
- 单对象增量用只有一项的 `change` 列表。`apply` 成功后序号已经消耗，即使 `publish`
  因容量不足失败也只需释放旧读者并重试发布。增加单对象快捷函数无法消除这一边界。
- `draw_list` 复制绘制依赖，排序键由调用方定义，空键隔开不可跨越的区间。
  批次与当前顺序绑定。先完成排序，再按设备绑定预算分批，最后逐批打包。
  保留自定义排序权，通用层不替标准技术猜测透明物体顺序。
- [数值批量编辑](../../design/rendering/material.md#123126-从参数到-uniform)已支持无设备调用。
  单项写入、清除和设备混合编辑共用数值校验。原先依赖重复赋值撤销准备的调用方，
  应直接放弃该候选或发起新准备。资源清除仍独立处理。

### P3 自定义管线

[rendering/pipeline.h](../../../include/granit/rendering/pipeline.h) 的工厂产生每个特性的状态。
按[自定义特性消费者](../../../tests/regression/rendering/graph_case.h)走读下列问题。

- P3.1 从空 `pipeline_definition` 注册自定义特性，说明工厂、`prepare` 和 `build`
  需要提供的签名，以及必需输入缺失、可选项未就绪和构图失败分别如何定位。
- P3.2 一个设备上的两个视图独立实例化。验证失败后序号、特性状态、`built_frame`
  和历史纹理能否安全复用。`publish_history` 仅返回布尔值，检查调用方能否决定重试或丢弃。

**P3 结论**　保留按视图实例化与可选跳过。工厂按设备构造状态，`prepare`
返回 `readiness`，`build` 返回成功标志。可选特性只能在开始构图前跳过。
必需项等待时检查 `pipeline_error.index` 和 `reason`，可重用帧序号，
特性自己的准备进度仍在。详见[实现](../../../src/rendering/pipeline.cpp)。

`publish_history` 的 `false` 不能区分未完成和过期。宿主可先检查提交状态与队列完成点，
未完成则稍后检查，已完成但发布失败可丢弃本次历史。保持现有返回值，
待出现需要按具体失败原因恢复的调用方再评估细分错误。新一轮准备会撤销旧发布资格。

### P4 标准效果

[标准管线设计](../../design/rendering/render-pipeline.md)覆盖下列组合。以最小可见输出为起点，
逐项增加效果，检查默认值、异步准备和失败后的降级路径。

| 入口（`standard/`） | 验收任务 |
|---|---|
| `material/surface.h`、`forward/unlit.h` | P4.1 从[无光照绘制](../../../tests/regression/rendering/unlit_case.h)建立最短路径，标明需要的制品与材质槽。 |
| `forward/opaque.h`、`forward/forward.h`、`lighting/lighting.h`、`post/post.h` | P4.2 从场景组合 Forward，区分 HDR、色调映射与最终输出编码，核对哪些准备必须由调用方完成。 |
| `shadow/shadow.h`、`environment/environment.h` | P4.3 核对阴影缓存的 `begin/poll` 和环境请求的 `try_take`，逐项说明等待、重用及资源失效。 |
| `canvas/canvas.h`、`debug/debug_draw.h`、`text/text.h` | P4.4 同帧叠加画布、调试图元与文字，验证字形上传未完成及视口变化时的处理。 |
| `picking/picking.h` | P4.5 `try_take` 双层可选值分别表示等待与背景。分开验证命中、背景、对象过期和重复取值。 |

**P4 结论**　保留按需组合。`forward_recipe::compose` 接收已准备的场景和色调映射，
应用明确选择曝光和输出编码。按[查看器](../../../examples/model_viewer/viewer.h)的顺序，
准备环境、阴影与场景后再装配配方。阴影 `begin` 的布尔值表示缓存命中，
`poll` 交付绘制依赖，实际写入由主图执行。不能把命中解释为本帧 GPU 已完成。

画布、文字和调试绘制保留独立准备与交付。字形未就绪时，调用方可以延后文字层；
不能据此假定库会自动替换字体。拾取外层空值继续等待，成功的内层空值表示背景，
`stale_object` 表示旧快照的对象已失效。建议保留三个语义并在调用处显式分支，
避免对结果连续取值。见[拾取接口](../../../include/granit/standard/picking/picking.h)。

### P5 设备与提交

| 入口（`gpu/`） | 验收任务 |
|---|---|
| `backend.h`、`device.h` | P5.1 从[首次启动](../../tutorials/device.md)开始，覆盖初始化中退出、故障报告和排空。保留宿主推进职责。 |
| `device.h`、`surface_source.h` | P5.2 对照[呈现契约](../../design/gpu/presentation-api.md)，核对帧租约、窗口重配、最后一次呈现与关闭顺序。 |
| `device.h` | P5.3 串联[传输](../../design/gpu/transfer-api.md)、[命令](../../design/gpu/command-recording.md)和[绑定](../../design/gpu/binding-pipeline.md)，验证上传、回读、保活和提交失败的重试资格。 |
| `shader_library.h` | P5.4 同一 CPU 制品交付两台设备。区分静态绑定预检、实际布局错误和后端模块失败，核对调用方保留旧版本的责任。 |

**P5 结论**　保留实例统一推进和独立回执。启动中退出时不再交付新设备，
继续推进至 `drained()`。资源预检不能替代最终绑定校验，命令保活不能替代提交接纳。
CPU 库可共用，模块按设备分别持有，新候选失败时旧版本由调用方保留。
帧租约、图像资格、提交观察者和呈现回执分别管理，不能合并为一次布尔成功。
见[设备生命周期消费者](../../../tests/backends/common/lifecycle.cpp)。

### P6 诊断与适配

- P6.1 `gpu/device.h` 同时提供 [保活检查](../../design/diagnostics-testing.md) 和
  [性能分析](../../guides/gpu-profiling.md)。检查输出截断、样本未就绪及故障报告时的错误保留。
- P6.2 `integrations/sdl3/gpu_surface.h` 的宿主先初始化 SDL 视频，窗口必须活到
  Surface 排空。核对[主循环](../../../examples/model_viewer/viewer.h)提前退出的顺序。
- P6.3 `integrations/imgui/renderer.h` 使用宿主提供的 ImGui。按
  [适配器消费者](../../../tests/packaging/imgui/live.h)检查捕获、推进、发布、取走与解除绑定，
  包括纹理冲突和宿主提前关闭。

**P6 结论**　保留按需诊断和宿主依赖注入。`inspect` 的 `truncated` 表示输出不完整，
记录 ID 用于关联，不能当作资源句柄。报告空间不足时仍应读取设备首错和排空状态。
SDL 视频与窗口由宿主维护，ImGui 纹理登记也需要宿主参与。按
`capture → advance → publish → take` 使用，准备中不得重复捕获或直接解除绑定。
[冲突测试](../../../tests/packaging/imgui/main.cpp)与真实纹理表测试分别覆盖非法输入和发布冲突。

### P7 跨模块消费

- P7.1 [Shader Tools](../../design/rendering/shader-tools-api.md) 的 `shader_tools/` 下，
  `source.h`、`program.h`、`definition.h`、`variant.h` 描述输入与计划，
  `compiler.h`、`reflection.h`、`artifact.h`、`cache.h` 参与编译与交付。
  验证只携带编码制品的应用可独立使用运行库，宿主编译器和验证器留在工具端。
- P7.2 对照[模型查看器](../../../examples/model_viewer/README.md)，从空应用走通启动、首帧、调整尺寸和关闭。
  标注哪些对象跨帧持有、哪些结果只能取一次、哪些等待要继续推进实例。示例展示正常用法，
  故障注入和双端像素断言留在 `tests/`。

**P7 结论**　维持宿主工具与目标运行库分包。宿主编译并编码阶段，目标用
`shader_library::load_encoded` 恢复制品，窗口应用负责推进、呈现和关闭。
[独立消费者](../../../tests/packaging/gpu/CMakeLists.txt)和[查看器](../../../examples/model_viewer/viewer.h)
分别说明安装依赖与实际调用。避免把查看器的等待循环提升成通用阻塞接口。

| 调用方要判断什么 | 入口 | 恢复方式 |
|---|---|---|
| 设备是否继续推进 | `instance::poll` | 宿主事件循环调用，关闭期间继续推进 |
| 当前批次是否准备好 | `execution::poll`、`prepared_material::poll` | 成功值为假继续等待，失败按各自契约恢复 |
| 一次性结果是否已交付 | 设备请求和绘制请求的 `try_take` | 外层空值等待，取到后检查成功或错误，不重复取走 |
| 是否发布新状态 | `scene::publish`、`material_instance::publish` | 前者可能需释放读者，后者需确认候选修订仍有效 |
| 是否可重放 | `submit_receipt`、`present_receipt` | 分开处理提交接纳和呈现资格，禁止因呈现暂忙重放提交 |

## 评审出口

每项给出保留、改进文档或调整接口的判断，附最小调用路径和失败路径证据。
沿用[验收分级](../../design/public-api.md#怎样判定完成)。同名 `poll` 不一定返回相同结果，
先按是否推进、是否消费以及失败后能否重试核对语义，避免仅为统一拼写改动接口。
涉及所有权、跨库身份或执行模型变化时，单列方案与影响交由用户决定。
