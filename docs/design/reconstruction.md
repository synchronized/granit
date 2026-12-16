<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 重建策略与模块处置

[目标设计](README.md) · 适用于新架构。旧线已有 [v0.74.1](../versions/v0.74.1.md)
等公开版本。现行兼容、迁移及发布规则继续适用于已交付产品。归档中“尚未发布”的前提
只能用于尚未交付的新架构，不能据此删除旧接口、数据或撤回版本承诺。

## GRANIT-000 首轮只读核对

基线为 [c9a8d09b](https://github.com/synchronized/granit/tree/c9a8d09bf85d650858be168d7a283b581828a2c9)。
核对时 main 工作区干净，工程版本为 0.74.1。以下事实用于确定迁移范围，
未开展新 Core 构建或设备验收。开始实施时重新核对增量和实际解析结果。

| 范围 | 已核对的入口 | 对任务的影响 |
|---|---|---|
| API 与身份 | [C++ 创建入口](../../legacy/include/granit/renderer/renderer.hpp)调用 `granit_renderer_create`，当前通过 C ABI 隔离 | 001、010–016 定义新设备域，保留现行接口检查直至获准切换 |
| 构建 | [现行产品配置](../../legacy/CMakeLists.txt)加载平台、着色器、资产和安装模块，[库目标](../../legacy/src/CMakeLists.txt)为 `granit::granit` | 002 证明不依赖窗口或离线工具的独立入口。003 核对真实消费者 |
| 依赖 | [第三方目标](../../3rd/CMakeLists.txt)使用 Vulkan-Headers 与 Volk 1.4.350、VMA 3.3.0。现有构建未接入 Caors | 002/003 记录 CaorsBuild 来源、运行库身份与直接依赖，不能以相邻目录的 HEAD 代替固定版本 |
| 平台与测试 | [预设](../../legacy/CMakePresets.json)提供 windows-clang-debug、linux-clang-debug 和 emscripten-debug。[测试入口](../../legacy/tests/CMakeLists.txt)注册 CTest，依赖由[专用模块](../../legacy/cmake/granit_test_dependencies.cmake)处理 | 004–007 验证错误、接纳和故障清理。023/024 实测后端。211–213 验证各配置和安装消费者 |
| 窗口 | [v0.70.0](../versions/v0.70.0.md) 已将原生窗口与 Surface 解耦，现有 Window 仍可用 | 050–063 验证宿主借用和独立关闭。214 再核对旧入口退役 |
| 图与渲染 | [v0.71.0](../versions/v0.71.0.md) 的 S-113 已交付实验性图。[v0.74.1](../versions/v0.74.1.md) 的 S-120 修复对象拾取相关释放 | M5–M7 保留访问错误、对象拾取和资源释放作为回归场景，不能继承旧所有权或认定新任务已通过 |

尚未批准具体复用项。正式处置需在 001 补齐各调用方及资产路径，按需核对独立算法。
未选择实际配置前，源码声明无法证明离线解析、最终链接或运行时隔离。

## 模块处置矩阵

GRANIT-001 以 [48ad200a](https://github.com/synchronized/granit/tree/48ad200ad0cfe558f1ea4144dcfe27056b0b5145)
为可恢复基线。与首轮审计相比仅文档及工程规则变化。下表给出现有消费场景和新契约的验收去向，
不表示目标已经实现。根目录构建新 Core，现行产品从 legacy 独立配置，两者不互相链接。
表中的退役表示目标范围。源码隔离不改变已发布产品的支持范围，删除另行授权。

| 领域 | 现有场景 | 处置 | 后续验收 |
|---|---|---|---|
| 设备、资源、句柄 | [buffer_test](../../legacy/tests/renderer/buffer_test.cpp) | 重建 Device 域和 Owner/Ref | 010–016 跨设备与代次、释放后失效 |
| 提交、完成与退休 | [render_view_submission_test](../../legacy/tests/pipeline/render_view_submission_test.cpp) | 重建队列及在途记录 | 017–025 无帧推进、设备丢失和安全回收 |
| 命令与资源状态 | [command_recorder_test](../../legacy/tests/renderer/command_recorder_test.cpp) | 重建录制和提交状态 | M2 拒绝、部分接纳、重用 |
| 传输与帧资源 | [readback_batch_test](../../legacy/tests/renderer/readback_batch_test.cpp) | 重建上传、回读与独立帧寿命 | 044–048、M4 回读结果与预算 |
| 绑定与缓存 | [pipeline_warmup_test](../../legacy/tests/renderer/pipeline_warmup_test.cpp) | 重建布局、绑定和创建服务 | M2、M4 显式布局、取消、缓存失效 |
| 渲染图 | [render_graph](../../legacy/tests/render_graph) | 重建逻辑访问与执行绑定 | M5 循环、别名、回滚 |
| 材质 | [material_hot_reload_test](../../legacy/tests/material/material_hot_reload_test.cpp) | 重建不可变版本和发布 | M6 失败保留旧版本 |
| 渲染场景 | [multi_view_submission_test](../../legacy/tests/scene/multi_view_submission_test.cpp) | 重建快照与同步 | M6 慢视图不阻塞其他视图 |
| 渲染管线 | [render_pipeline_api_test](../../legacy/tests/pipeline/render_pipeline_api_test.cpp) | 重建通用管线和视图 | M7 拾取、资源释放、独立 Unlit |
| 显存、Surface 与呈现 | [window](../../legacy/tests/window) | 重建生命周期，仅独立原生操作可审查 | M3、M4 最后一代释放和实际预算 |
| Vulkan 与浏览器 WebGPU | [backend](../../legacy/tests/backend) | 隔离旧状态机，仅审查独立参数转换与能力查询 | 023、024、211 真实后端分别运行 |
| 着色器与编译 | [pipeline_test](../../legacy/tests/renderer/pipeline_test.cpp) | 离线工具独立，仅审查编译与反射算法 | M2 固定输入，M4 双目标产物 |
| 可见性与裁剪 | [scene_visibility_test](../../legacy/tests/scene/scene_visibility_test.cpp) | 仅审查独立算法 | M6 不同视图分别验证 |
| 标准效果 | [forward_pipeline_graph_test](../../legacy/tests/lighting/forward_pipeline_graph_test.cpp) | 重组标准技术，仅审查数学和着色算法 | M7 图像、光照与阴影 |
| 资产工具 | [asset_tools](../../legacy/tests/asset_tools) | 隔离旧归档，仅审查独立编码算法 | 181 独立工具消费者 |
| SDL3 与 ImGui | [integrations](../../legacy/tests/integrations) | 按需适配，不把宿主依赖传给 Core | 060、213 关闭集成后仍能安装消费 |
| 完整窗口后端 | [window](../../legacy/tests/window) | 从新架构退役，宿主拥有窗口，保留 Surface | M3 双目标关闭，214 核对退役 |
| 基础设施 | [core](../../legacy/tests/core) | 构建模块和运行库分开接入 Caors | 002、003 核对来源和传递依赖 |

资产与示例单独处置。保留 [第三方来源](../../3rd/README.md)、[示例资产](../../legacy/examples/assets)
及授权信息，旧生成产物与原始素材分离。示例公共辅助代码不进入核心，迁移时对照
[现有教程](../../legacy/examples/tutorials)验证真实场景。旧 C ABI 和安装消费者继续由原产品测试覆盖，
214 按调用方核对退出情况。当前没有批准复制的代码或需要转换的数据。

核心模块按新契约独立设计。核对现状可以查公共入口、调用方、测试及构建边界，
不要依据旧核心实现复刻所有权或执行模型。选择性复用只开放审查资格。
逐项在对应任务记录来源、许可、独立性、适配和新测试。没有复用需要时停止审读旧实现。

## 一次性切换的边界

PRC01–13 允许新架构调整 API、ABI、命名、目标和资产格式，不为旧引擎维持永久兼容层。
原始素材、许可证和有价值的作者数据必须保护。测试资产可重新生成，必要的一次性转换须保持
引用一致性并记录身份映射。新格式仍需版本、边界校验和不支持版本的拒绝路径。
公开版本的破坏性调整须按[兼容策略](../reference/compatibility.md)另行收口。

PRC14–20 要求测试围绕新契约，基准保留有价值的场景，示例使用正式接口。
隔离期间保留现行产品的独立构建。消费者验收和旧线退役分别取证，不能用一方通过代替另一方。

## 隔离与目录

- 隔离前的可恢复提交为 [ae45d32f](https://github.com/synchronized/granit/tree/ae45d32f036c4c639391607e769e64c737094662)。
  现行产品已集中到 [legacy](../../legacy/CMakeLists.txt)。根项目默认构建新架构，
  现行产品独立配置，见[入口选择](../guides/build.md#选择源码入口)。
  第三方目录、通用构建模块、仓库脚本和文档在根目录维护。
- 新公共头和源码按 gpu、render_graph、rendering、standard、shader_tools、asset_tools、
  integrations 组织。传输和回收归 gpu 内部，逻辑层次不决定物理库数量。
- 新 C++ 接口采用 .h 与 .cpp，公共头独立编译。按需提供领域聚合头。库内直接包含依赖。
  前置声明不消除架构依赖，不强制 PImpl。模板可内联、拆至安装的 detail 头或分离非模板实现。
- 公共生成头按相同逻辑路径安装，纯私有头和后端配置不安装。构建配置不能代替运行时能力探测。
  每个物理库负责导出宏。构建树和安装树须暴露一致的使用要求，不泄漏私有路径。
- 独立消费者验证静态及共享最终链接、安装重定位和无窗口路径。目标命名与实际依赖属性
  在 002/003 核验，详见[构建契约](build-platform.md)。

## 重建规则

- GLI01：采用 Legacy Isolation
- GLI02：继承 GLR 通用原则
- GLI03：保留根 include/src
- GLI04：新构建独立，Legacy 不要求可构建
- GLI05：仅允许任务驱动清单内独立 Native Vulkan 或浏览器 WebGPU 操作复用（参数/格式转换、能力查询、内存类型选择等）。不得包装旧 Renderer/Registry 或迁移 Backend 状态机。
- GLI06：Resource Ownership、Identity/Generation、Handle/Ref/View、Command、Submission、Callback 与 Device Lost 生命周期按新契约重建。仅独立 Slot Allocation 算法可审查复用。
- GLI07：GPU Core 独立验收
- GLI08：实际 GPU Completion 与必要 Retirement 是 GPU Core 早期正确性门禁，不依赖可选 GPU Infrastructure 或 Caors Async/Jobs。终态、完成、解除保活及销毁分离，Device Lost 不证明安全释放。
- GLI09：早期 Offscreen Triangle + Readback，验证无窗口 Device、资源、Pipeline、命令、提交、真实完成及像素。独立测试记录/提交后 Owner 释放、多提交/多 Queue、观察者寿命、接纳失败、Device Lost 与关闭，不以绘制成功替代生命周期验收。
- GLI10：Shader/Asset Tools 保持构建侧独立边界。GPU 加速工具显式依赖 GPU。旧派生 Artifact/Cache 默认重建，无长期兼容 Reader。
- GLI11：Standard 非 GPU Core 前置
- GLI12：Render Graph/Material/Scene/Pipeline 按新契约重建。Standard 仅复用获准独立 Shader/数学算法，不继承 Binding、Pass 或资源状态。
- GLI13：保留 GRANIT 任务编号
- GLI14：建立 Migration Map
- GLI15：消费者验收后退役 Legacy
- GLI16：Caors 不整体重建

## 跨模块实施约束

- GAC01：独立图形与渲染基础设施库
- GAC02：GPU Core 独立使用
- GAC03：标准技术建立于通用 Framework
- GAC04：Shader Tools 非 GPU Core 必需
- GAC05：外部 Integration 可选
- GAC06：逻辑模块与物理库分离
- GAC07：不强制每模块独立 Target
- GAC08：依赖方向遵守职责
- GAC09：C++ snake_case
- GAC10：统一 Owner/Ref/ID/Snapshot/Lease
- GAC11：不强制 Handle 后缀
- GAC12：首版不重复维护 C ABI 与 C++ Wrapper
- GAC13：新 Core + 选择性迁移
- GAC14：旧 API 不限制新架构
- GAC15：仅允许清单内独立算法可参考旧实现
- GAC16：退役不强制等价替代
- GAC17：处置记录真实需求及验收
- GAC18：明确 Deferred Capability
- GAC19：简化内部实现而非削弱契约
- GAC20：垂直功能链实施
- GAC21：早期 Headless 验收
- GAC22：生命周期正确性优先
- GAC23：诊断测试贯穿阶段
- GAC24：Caors 当前完整版本验收后进入 Granit。不等待明确未来版本能力
- GAC25：区分必要依赖与可选集成
- GAC26：GPU Core 不强制 Jobs/Async
- GAC27：Gneiss 分阶段接入
- GAC28：独立示例及验收
- GAC29：Portable/Native 共享 API
- GAC30：高级能力明确 Feature/Limit
- GAC31：不隐式语义降级
- GAC32：架构确认不等于实现
- GAC33：退役与新能力验收分别记录
- GAC34：任务可追踪依赖及验收
- GAC35：实施前重新固定源码 commit
- GAC36：不重复已有实施任务

## 跨项目次序

- AFR01：Granit/Gneiss 架构优先重建
- AFR02：不以最大化旧代码复用为目标
- AFR03：核心架构默认 Clean Reconstruction
- AFR04：Clean Reconstruction 不参考旧模块实现
- AFR05：仅选择性复用独立算法及底层操作
- AFR06：复用不得继承旧所有权及生命周期
- AFR15：Granit GPU Core 公共架构重建
- AFR16：Granit Submission/Completion/Retirement 重建
- AFR17：Granit Render Graph 重建
- AFR18：Granit Material System 重建
- AFR19：Granit Render Scene 重建
- AFR20：Granit Render Pipeline 重建
- AFR21：Vulkan/WebGPU 独立底层操作可选择复用
- AFR22：Shader/模型/图像/几何算法可选择复用
- AFR23：Caors 原地增量演进
- AFR24：保护仍需保留的作者数据及其身份（本轮修订：不要求保留所有旧测试资产或旧 GUID）
- AFR25：数据迁移与代码复用独立管理
- AFR26：建立 Module Reconstruction Matrix
- AFR27：建立任务驱动 Legacy Reuse Allowlist。仅核验实际所需独立算法，记录来源、许可证、独立性、适配及新契约测试。不得继承旧状态、所有权或生命周期。
- AFR28：停止无复用价值的旧实现审计
- AFR29：核验新依赖实际 API
- AFR30：新测试以正式契约为权威
- AFR31：不重建已退役功能
- AFR32：分阶段可构建及验收

F03 / SLC01–10 按 Caors、Granit、Gneiss 的顺序完成各自必需契约与交接。
设计准备和只读核对可先行。上游独立消费者验收后交接，下游实际接入由消费方证明。
未完成项见[实施清单](../implementation.md)。可选、延期及未来能力不自动进入必需范围，
缩减已确认范围需另行决策。离屏绘制等检查点不能代替完整版本验收。
