<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 架构与公共边界

[目标设计](README.md) · GAF。当前实现见[架构与资源寿命](../concepts/architecture.md)。

## 层次与依赖

GPU Core 提供设备、队列、资源和命令。上传、回读、帧资源等服务建立在 Core 之上。
必要的安全回收始终由核心保证。渲染图、着色器、材质与场景为上层技术提供基础，
标准 PBR、光照和具体管线依赖这些基础。工具、语言绑定、宿主集成按需接入。

一个通用逻辑队列不限制后端物理队列数量。设备创建操作的签名、具体库和导出目标待核验。
物理组织和旧模块处置见[重建策略](reconstruction.md)。

### 目标目录与实际依赖

依据 [GLI 重建约束](reconstruction.md) 和 v0.269 的 L3、L4 分层，公共头以
`include/granit/` 为根，实现以 `src/` 为根，单元测试按领域放在 `tests/`。
目录决定代码归属。物理库和安装组件按消费需求划分，C++ 名称遵循本文命名表。

| 相对目录 | 职责与依赖 |
|---|---|
| `gpu/` | 设备、资源、传输、提交、回收和呈现。后端仅在 `src/gpu/backends/` |
| `render_graph/` | 逻辑版本、图编译与执行，依赖 GPU |
| `rendering/` | L3 几何、材质模板、场景、绘制列表、通用管线，依赖图和 GPU |
| `standard/` | L4 标准材质与渲染技术，依赖 L3，Slang 在 `include/granit/standard/slang/` |
| `shader_tools/` | 宿主着色器工具，独立构建 |
| `asset_tools/` | 预留资产工具边界，尚无独立实现 |
| `integrations/` | 可选宿主适配。仅头文件的适配器只需公共目录 |

[通用框架](../../src/rendering/CMakeLists.txt)不引用具体效果或宿主库。
[标准层](../../src/standard/CMakeLists.txt)按 `material`、`forward`、`lighting`、
`shadow`、`environment`、`post`、`canvas`、`text`、`debug`、`picking` 组织。
它们沿用 `granit::rendering` 命名空间，链接入口见[构建指南](../guides/build.md)。
标准层内部的 Canvas 和 Text 不要求构建 PBR 场景。库间私有访问只在源码树可见。

`examples/` 保存宿主和示例资产处理代码，`examples/common/` 共享相机等辅助代码。
宿主工具在构建目录生成示例制品，回归基准归 `tests/support/` 管理，均不安装。
跨领域使用路径由 `tests/packaging/` 验证，构建逻辑由
`cmake/` 管理。旧实现和第三方副本见[归档](reconstruction.md)。

### GPU Core 源码布局

公共头位于 [include/granit/gpu](../../include/granit/gpu/)，按使用场景组织。宿主只链接
`granit::gpu`。新增资源和命令接口时按功能拆分公共头，后端类型留在实现目录中。

[GPU Core](../../src/gpu/CMakeLists.txt) 按职责组织私有实现。目录不对应独立的安装组件。

| 目录 | 职责 |
| --- | --- |
| `core/` | 设备生命周期、资源身份和所有权 |
| `memory/` | 资源校验、内存预算与暂存空间 |
| `command/` | 录制、提交、完成与回收 |
| `pipeline/` | 绑定布局、管线契约和校验 |
| `presentation/` | 跨后端的表面目标和呈现能力匹配 |
| `diagnostics/` | 操作标识、错误分类和日志适配 |
| `backends/` | [设备后端契约](../../src/gpu/backends/device_backend.h)与原生实现 |

构建按目标平台选择 [Vulkan](../../src/gpu/backends/vulkan/backend.cmake) 或
[WebGPU](../../src/gpu/backends/webgpu/backend.cmake)。各自维护设备、资源、命令、
管线和交换链实现。原生头和回调状态只在所属后端共享。公共实现通过后端契约调用，
两个后端不互相包含。Vulkan 的 Volk 实现只在设备翻译单元中实例化。

[内部测试](../../tests/unit/gpu/CMakeLists.txt)按核心契约、模拟后端和真实后端分组。
[外部消费者](../../tests/packaging/gpu/)独立检查公开头、链接及宿主集成。

## 基础契约

- GAF01：Granit 独立可复用。支持独立构建、安装 Package 与固定源码消费。复用宿主提供的兼容依赖，冲突明确失败。GPU Core 不依赖 SDL3。可选 SDL3 Surface Integration 与 Gneiss Host 共享兼容依赖，不恢复 Window Backend。
- GAF02：不以旧 API 兼容限制目标架构
- GAF03：C++ First
- GAF04：C ABI 可选 Binding
- GAF05：首版不强制 C Binding
- GAF06：原生 C++ 不依赖全局 Renderer Registry 分派
- GAF07：保留必要 Device-local Handle Table
- GAF08：直接复用 Caors。公共 C++ API 使用 Caors 类型，见[公开类型与消费要求](caors-integration.md)。
- GAF09：不建立大规模兼容层
- GAF10：Granit 定义 GPU 领域错误
- GAF11：GPU Core 不强制 Async/Jobs
- GAF12：CPU Async 与 GPU Completion 分离
- GAF13：Granit 管理 GPU Memory
- GAF14：GPU 实际 Backing Allocation 预算仅在实际释放后归还。内部 Slice/Slot 安全复用只恢复对应容量，不归还仍保留的 Backing 预算（GMT07、GSR31）。
- GAF15：Instance/Adapter/Device 职责分离
- GAF16：Device 为低层资源根
- GAF17：Renderer 为高层概念
- GAF18：简单创建与高级选择路径
- GAF19：非阻塞初始化
- GAF20：初始化操作与可用 Device 分离
- GAF21：明确 Owner 与稳定 State
- GAF22：不默认所有 GPU 对象共享拥有 Device
- GAF23：显式关闭及排空
- GAF24：首版单通用 Queue
- GAF25：Submission Identity 保留 Queue/Device 归属
- GAF26：多 Queue 后续扩展
- GAF27：Frame Context 非所有 GPU 工作前提
- GAF28：Frames In Flight 非 Device 固有属性
- GAF29：Frame/Submission/Present/Completion 分离
- GAF30：逻辑模块与物理库边界分离

GAF15–23 的[公共调用与退出顺序](gpu/device-api.md)区分已确认的生命周期原则和待评审的公共签名。

## C05-D03–06 平台契约

复用 Caors 平台探测，按[PLT07 构建矩阵](build-platform.md)构建单一生产后端。Native 仅 Vulkan，Emscripten 仅 Browser WebGPU。Platform 处理宿主和目标环境，Backend 负责设备、命令、同步与呈现适配。窗口系统仍按 GC-A10 退役。

- 保留统一 GPU 对象和访问契约，具体实现可在构建期直接绑定。公共核心头不要求 Vulkan 或 WebGPU 专属头文件。后端特有互操作按 API07 隔离。
- 设备选择、格式和限制检查、设备代次与丢失处理仍然必要。一次构建只有一个后端，仍可有多个设备、窗口或视图。禁止用平台枚举推断全部 feature 或 limit。
- 不为未来 API 引入动态分派注册表、占位模块或插件 ABI。Native 编辑器在 Vulkan 上预览。Web 目标的实际呈现由浏览器验证。
- 断开高级服务依赖：GPU Core 可直接接受目标着色器、显式布局和固定状态，完成离屏绘制与计算。工具与服务通过数据接入。详见[Shader 目标与工具链](rendering/shader.md)、[Binding 与 Pipeline](gpu/binding-pipeline.md)及[Render Graph](rendering/render-graph.md)。

## 公共命名与身份

B01、B02 采用小写下划线。下表只固定命名，生命周期和行为由链接中的领域契约定义。
不导出永久缩写或旧名别名。Surface、Swapchain 和取得的图像属于 GPU，完整窗口由宿主管理。
跨项目同名不意味着共用基类、实例或存储。跨领域使用限定名。

| 符号 | 归属 | 命名状态 | 契约 |
|---|---|---|---|
| granit::gpu | Granit | 已确认 | B01-D05 / [Architecture](architecture.md) |
| granit::render_graph | Granit | 已确认 | B01-D05 / [Architecture](architecture.md) |
| granit::rendering | Granit | 已确认 | B01-D05 / [Architecture](architecture.md) |
| granit::gpu::device | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::queue | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::buffer | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::texture | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::sampler | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::buffer_ref | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::texture_ref | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::texture_view | Granit gpu | 已确认 | B01-D05 / GRO / [权威文档](gpu/resource-ownership.md) |
| granit::gpu::graphics_pipeline | Granit gpu | 已确认 | B01-D05 / GPU binding/pipeline / [权威文档](gpu/binding-pipeline.md) |
| granit::gpu::compute_pipeline | Granit gpu | 已确认 | B01-D05 / GPU binding/pipeline / [权威文档](gpu/binding-pipeline.md) |
| granit::gpu::command_encoder | Granit gpu | 已确认 | B01-D05 / GPU recording / [权威文档](gpu/command-recording.md) |
| granit::gpu::submission | Granit gpu | 已确认 | B01-D05 / GSR / [权威文档](gpu/submission-retirement.md) |
| granit::gpu::frame_context | Granit gpu | 已确认 | B01-D05 / GFP / [权威文档](gpu/frame-presentation.md) |
| granit::gpu::surface | Granit gpu | 已确认 | B01-D05 / GFP / [权威文档](gpu/frame-presentation.md) |
| granit::gpu::swapchain | Granit gpu | 已确认 | B01-D05 / GFP / [权威文档](gpu/frame-presentation.md) |
| granit::gpu::acquired_image | Granit gpu | 已确认 | B01-D05 / GFP / [权威文档](gpu/frame-presentation.md) |
| granit::render_graph::graph | Granit render_graph | 已确认 | B01-D05 / GRG / [权威文档](rendering/render-graph.md) |
| granit::render_graph::builder | Granit render_graph | 已确认 | B01-D05 / GRG / [权威文档](rendering/render-graph.md) |
| granit::render_graph::compiled_plan | Granit render_graph | 已确认 | B01-D05 / GRG / [权威文档](rendering/render-graph.md) |
| granit::render_graph::execution | Granit render_graph | 已确认 | B01-D05 / GRG / [权威文档](rendering/render-graph.md) |
| granit::rendering::scene | Granit rendering | 已确认 | B01-D05 / GSC / [权威文档](rendering/render-scene.md) |
| granit::rendering::snapshot | Granit rendering | 已确认 | B01-D05 / GSC / [权威文档](rendering/render-scene.md) |
| granit::rendering::view | Granit rendering | 已确认 | B01-D05 / GSC / [权威文档](rendering/render-scene.md) |
| granit::rendering::object_id | Granit rendering | 已确认 | B01-D05 / GSC / [权威文档](rendering/render-scene.md) |
| granit::rendering::object | Granit rendering | 已确认 | B01-D05 / GSC / [权威文档](rendering/render-scene.md) |
| granit::rendering::geometry | Granit rendering | 已确认 | B01-D05 / GSC / [权威文档](rendering/render-scene.md) |
| granit::rendering::mesh | Granit rendering | 已确认 | B01-D05 / GSC / [权威文档](rendering/render-scene.md) |
| granit::rendering::pipeline | Granit rendering | 已确认 | B01-D05 / Render Pipeline / [权威文档](rendering/render-pipeline.md) |
| granit::rendering::material | Granit rendering | 已确认 | B01-D05 / Material / [权威文档](rendering/material.md) |
| granit::rendering::material_instance | Granit rendering | 已确认 | B01-D05 / Material / [权威文档](rendering/material.md) |
| granit::rendering::material_template | Granit rendering | 已确认 | B01-D05 / Material / [权威文档](rendering/material.md) |

B04 要求在所属设备、队列和代次内验证身份。代次耗尽时退休槽位、拒绝分配或在合法重建边界
更换作用域，不能让旧身份因回绕复活。修订号只在所属对象和版本维度内比较。序列化须显式映射，
令牌不授予权限。

B05 区分接纳、执行结果和业务结果。外部输入在运行时校验，部分成功须有明确契约。
领域错误在适配边界转换，诊断失败不能覆盖原始错误。长期报告须持有内容或保证来源有效。
Result 和 try_ 不暗示 noexcept。错误与异步接入见[Caors 消费边界](caors-integration.md)。
