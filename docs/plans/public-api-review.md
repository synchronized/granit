<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 公共 API 使用侧评审

[组件与链接方式](../reference/modules.md) · [评审方法](../design/public-api.md) ·
[实施任务](implementation.md) · [编译核对](../records/acceptance.md#公共头与命名基线)

P0 已完成模块盘点，P1 已走读渲染图。P2–P7 按下表逐条走读，优先验证现有接口能否完成任务。
这里只评审 Granit 独立使用路径。宿主负责窗口、事件循环、资产来源和发布策略。
Slang 泛型与设备重建的剩余验证保留在[原计划](implementation.md)，不计入本轮成果。

## 如何判定差异

以 Granit v0.269 的领域契约为基线，核对 v0.280 的同名领域设计及
`shared-public-api-naming-design-v0.280.md`。B01-D05 确认的
[名称与归属](../design/architecture.md#公共命名与身份)和候选函数签名分开检查。
以下差异需要验证使用代价。仅有拼写差异时沿用现有公共入口。

| 来源 | 候选调用或目标 | 当前入口与判断 |
|---|---|---|
| GRO 资源所有权 | `device.create_buffer(desc)` 直接返回所有者 | `request_buffer` 返回请求，宿主推进后取值。沿用已确认的异步模型，检查退出时仍能排空。 |
| GFP 帧与呈现 | `try_acquire`、`present`、`request_reconfigure` | [现行呈现](../design/gpu/presentation-api.md)另有回执和图像处置结果。需要据此决定保留、重试还是停止使用图像。 |
| GSC 场景同步 | 分项创建、更新、删除和发布 | `scene::replace` 全量替换，`apply` 批量增量，`publish` 单独交付快照。先验证单对象编辑是否易用。 |
| GMS 材质系统 v0.280 | `instance.apply(changes)` 一次混合修改 | `set` 可直接编辑单个数值，`edit` 批量入口要求设备。无设备时多次数值修改缺少一次原子提交入口，P2 核对实际需求。 |
| Shader Tools 仓内草案 | 单列 `diagnostic.h` | 现有 `diagnostic`、`build_error` 在 `source.h`。候选拆分不作为安装要求。 |

## 模块清单与验收问题

文件名相对 [include/granit](../../include/granit)。本表按调用任务归类，覆盖源码树的
32 个 C++ 公共头。生成头、标准着色器源文件和第三方头另计。每行的检查是后续评审问题，
现有测试可提供部分证据，不据此推定缺少实现。

### P1 渲染图

入口为 [render_graph/graph.h](../../include/granit/render_graph/graph.h)，见
[图定义与执行](../design/rendering/render-graph.md)和[独立消费测试](../../tests/packaging/gpu/graph_case.h)。

| 编号 | 使用任务 | 当前边界与待核对问题 |
|---|---|---|
| P1.1 | 导入两个缓冲区，复制并回读 | 导入返回槽，临时资源返回版本。检查 `initial()`、`write` 返回的新版本、`record` 和 `output` 或 `side_effect` 能否连成一个最小示例。只声明访问不会执行复制。 |
| P1.2 | 下一帧换输入，复用计划 | `finish()` 消耗构建器。区分按批绑定的外部资源与固定导入纹理的保活，验证替换、别名、失效和预算不足后如何重新开始。 |
| P1.3 | 等待准备、重试提交或退出 | `execution::poll` 的等待和失败必须分支处理。`submit` 外层为图错误，内层为 GPU 回执。验证容量拒绝后安全重试、接纳不明后禁止重放、取消后继续排空。 |
| P1.4 | 将同一绘制流程接到窗口 | 说明何时取得图像、提交与呈现分别交付什么，以及尺寸变化后谁负责取消。对照[查看器](../../examples/model_viewer/viewer.h)的窗口路径和离屏路径。 |

**P1 结论**　保留现有四个对象与分层错误。启动时处理声明和录制错误，跨帧保留
`execution`，提交回执决定是否允许重试。将等待和失败分开后，调用方无需访问内部状态。
[编译与回读验证](../records/acceptance.md#渲染图使用侧评审)通过。窗口接纳后只重试呈现，
容量拒绝和接纳不明的处理已走读，未在本轮真实设备上强制触发这两种故障。

### P2 通用渲染数据

| 入口（`rendering/`） | 使用任务 | 待核对问题与证据 |
|---|---|---|
| `geometry.h`、`draw.h` | 交付缓冲区，建网格并生成绘制包 | `adopt` 转移所有权后，调用方何时能释放网格、流和实例数据。核对[几何与批次](../design/rendering/render-scene.md)的失败和跨设备路径。 |
| `scene.h` | 更新对象、发布快照、两个视图消费 | 分开处理同步点、快照容量和过期对象。视图关闭时终止[驻留需求反馈](../design/integration/streaming.md)，资源加载由宿主决定。见[场景测试](../../tests/rendering/scene_test.cpp)。 |
| `material.h` | 编辑、准备、发布、迁移 | 核对数值批量失败、撤回晚到候选、清除最后一项设备资源后换设备。保留已验的[跨 Program 映射](../records/acceptance.md#跨-program-材质映射与管线复用)，单独复审 [edit 与当前快照](../../tests/packaging/gpu/material_case.h)。 |

### P3 自定义管线

[rendering/pipeline.h](../../include/granit/rendering/pipeline.h) 的工厂产生每个特性的状态。
按[自定义特性消费者](../../tests/packaging/gpu/graph_case.h)走读下列问题。

- P3.1 从空 `pipeline_definition` 注册自定义特性，说明工厂、`prepare` 和 `build`
  需要提供的签名，以及必需输入缺失、可选项未就绪和构图失败分别如何定位。
- P3.2 一个设备上的两个视图独立实例化。验证失败后序号、特性状态、`built_frame`
  和历史纹理能否安全复用。`publish_history` 仅返回布尔值，检查调用方能否决定重试或丢弃。

### P4 标准效果

[标准管线设计](../design/rendering/render-pipeline.md)覆盖下列组合。以最小可见输出为起点，
逐项增加效果，检查默认值、异步准备和失败后的降级路径。

| 入口（`standard/`） | 验收任务 |
|---|---|
| `material/surface.h`、`forward/unlit.h` | P4.1 从[无光照绘制](../../tests/packaging/gpu/unlit_case.h)建立最短路径，标明需要的制品与材质槽。 |
| `forward/opaque.h`、`forward/forward.h`、`lighting/lighting.h`、`post/post.h` | P4.2 从场景组合 Forward，区分 HDR、色调映射与最终输出编码，核对哪些准备必须由调用方完成。 |
| `shadow/shadow.h`、`environment/environment.h` | P4.3 核对阴影缓存的 `begin/poll` 和环境请求的 `try_take`，逐项说明等待、重用及资源失效。 |
| `canvas/canvas.h`、`debug/debug_draw.h`、`text/text.h` | P4.4 同帧叠加画布、调试图元与文字，验证字形上传未完成及视口变化时的处理。 |
| `picking/picking.h` | P4.5 `try_take` 双层可选值分别表示等待与背景。分开验证命中、背景、对象过期和重复取值。 |

### P5 设备与提交

| 入口（`gpu/`） | 验收任务 |
|---|---|
| `backend.h`、`device.h` | P5.1 从[首次启动](../tutorials/device.md)开始，覆盖初始化中退出、故障报告和排空。保留宿主推进职责。 |
| `device.h`、`surface_source.h` | P5.2 对照[呈现契约](../design/gpu/presentation-api.md)，核对帧租约、窗口重配、最后一次呈现与关闭顺序。 |
| `device.h` | P5.3 串联[传输](../design/gpu/transfer-api.md)、[命令](../design/gpu/command-recording.md)和[绑定](../design/gpu/binding-pipeline.md)，验证上传、回读、保活和提交失败的重试资格。 |
| `shader_library.h` | P5.4 同一 CPU 制品交付两台设备。区分静态绑定预检、实际布局错误和后端模块失败，核对调用方保留旧版本的责任。 |

### P6 诊断与适配

- P6.1 `gpu/device.h` 同时提供 [保活检查](../design/diagnostics-testing.md) 和
  [性能分析](../guides/gpu-profiling.md)。检查输出截断、样本未就绪及故障报告时的错误保留。
- P6.2 `integrations/sdl3/gpu_surface.h` 的宿主先初始化 SDL 视频，窗口必须活到
  Surface 排空。核对[主循环](../../examples/model_viewer/viewer.h)提前退出的顺序。
- P6.3 `integrations/imgui/renderer.h` 使用宿主提供的 ImGui。按
  [适配器消费者](../../tests/packaging/imgui/live.h)检查捕获、推进、发布、取走与解除绑定，
  包括纹理冲突和宿主提前关闭。

### P7 跨模块消费

- P7.1 [Shader Tools](../design/rendering/shader-tools-api.md) 的 `shader_tools/` 下，
  `source.h`、`program.h`、`definition.h`、`variant.h` 描述输入与计划，
  `compiler.h`、`reflection.h`、`artifact.h`、`cache.h` 参与编译与交付。
  验证只携带编码制品的应用可独立使用运行库，宿主编译器和验证器留在工具端。
- P7.2 对照[模型查看器](../guides/model-viewer.md)，从空应用走通启动、首帧、调整尺寸和关闭。
  标注哪些对象跨帧持有、哪些结果只能取一次、哪些等待要继续推进实例。示例展示正常用法，
  故障注入和双端像素断言留在 `tests/`。

## 评审出口

每项给出保留、改进文档或调整接口的判断，附最小调用路径和失败路径证据。
沿用[验收分级](../design/public-api.md#怎样判定完成)。同名 `poll` 不一定返回相同结果，
先按是否推进、是否消费以及失败后能否重试核对语义，避免仅为统一拼写改动接口。
涉及所有权、跨库身份或执行模型变化时，单列方案与影响交由用户决定。
