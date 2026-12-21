<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 重建策略与模块处置

[目标设计](README.md) · [切换前审计](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/reconstruction-audit.md)

## 一次性切换的边界

PRC01–13 允许新架构调整 API、ABI、命名、目标和资产格式，不为旧引擎维持永久兼容层。
原始素材、许可证和有价值的作者数据必须保护。测试资产可重新生成，必要的一次性转换须保持
引用一致性并记录身份映射。新格式仍需版本、边界校验和不支持版本的拒绝路径。
公开版本的破坏性调整须按[兼容策略](https://github.com/synchronized/granit/blob/5416b6d21e10ec63f9804a3400130942998dc426/legacy/docs/reference/compatibility.md)另行收口。

PRC14–20 要求测试围绕新契约，基准保留有价值的场景，示例使用正式接口。
消费者验收和旧线退役分别取证，不能用一方通过代替另一方。

## 隔离与目录

- 隔离前的可恢复提交为 [ae45d32f](https://github.com/synchronized/granit/tree/ae45d32f036c4c639391607e769e64c737094662)。
  旧版 SDK 停止常规发布，源码与历史文档保存在
  [归档分支](https://github.com/synchronized/granit/tree/archive/legacy)。
  使用 `git fetch origin archive/legacy` 后执行
  `git worktree add --detach ../granit-legacy 5416b6d2` 可独立查阅。
  需要维护时从归档另建分支，保持归档引用不变。
- 新公共头和源码按 gpu、render_graph、rendering、standard、shader_tools、integrations 组织。
  [目标目录](architecture.md#目标目录与实际依赖)中的 `asset_tools` 仅预留边界。传输和回收归 gpu 内部，逻辑层次不决定物理库数量。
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
未完成项见[实施清单](../plans/implementation.md)。可选、延期及未来能力不自动进入必需范围，
缩减已确认范围需另行决策。离屏绘制等检查点不能代替完整版本验收。
