<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 重建目标设计

本索引保留 v0.269 的任务编号，按联合设计 v0.280 核对跨项目边界。
项目已接受的契约以本仓库的领域设计和[架构决策](../decisions/README.md)为准。
查当前接口先看[组件参考](../reference/modules.md)与[公共头](../../include/granit)。
GAF、GRO 等编号表达目标约束，不能据此推断所有路径都已实现。查运行结果时按
[验收记录](../records/acceptance.md)区分平台、测试替身与实际后端。
项目内部从本索引进入，无需准备包所在目录。领域页面维护行为，任务编号关联范围和验收证据。

[设计核对记录](../records/design-audit.md)列出本次检查的源码依据和验证边界。

[模块边界与着色器制品](module-boundaries.md)记录 v0.81.0 的依赖方向与接口草案。

## 联合设计的适用范围

- [Shader Tools](rendering/shader-tools-api.md)用 Slang 构建 Program，校验 Feature
  与入口组合。[材质布局](rendering/material-layout.md)按调用方提供的 GUID 关联物理字段。
  资产语法、GUID 生成、资源选择和持久化由宿主负责。
- [绑定与管线](gpu/binding-pipeline.md)核对实际视图、采样器和设备身份。
  [材质系统](rendering/material.md)按完整候选发布，已提交命令保留旧资源。
  [流送](integration/streaming.md)分别核对可见 mip 范围和实际驻留。
- [渲染管线](rendering/render-pipeline.md)区分 Feature 与图中的 Pass。
  宿主选择策略，记录阶段使用已准备的输入。[诊断](diagnostics-testing.md)按实际设备、
  提交和保活关系报告，外部资产身份由宿主关联。
- [构建契约](build-platform.md)的 PKG02 沿用独立发布的 CaorsBuild 与 Caors，
  分别锁定版本和摘要。联合设计中两者同版的假设不适用于当前依赖。

## 从哪里开始

1. [架构与公共边界](architecture.md)说明分层、所有权、后端和公共符号。
2. [重建策略与审计](reconstruction.md)说明现有模块处置、复用限制和数据保护。
3. [Caors 接入](caors-integration.md)与[构建和平台](build-platform.md)说明消费和交接条件。
   [Caors Async 需求规格](integration/caors-async-requirements.md)保留上游需求，当前用法见[协程指南](../guides/async.md#在-caors-协程中等待-gpu)。
   [复合请求的协程适配草案](integration/compound-async.md)区分完成通知、容量重试和宿主发布。
4. 从[公共 API 使用与验收](public-api.md)走读[设备启动与退出](gpu/device-api.md)和[资源创建、借用与提交](gpu/resource-api.md)。无窗口消费者已覆盖绘制、计算与回读。窗口来源、能力查询、交换链配置、呈现和[帧租约](gpu/presentation-api.md#058059-帧上下文与租约)已接入。
5. 按[路线图](../roadmap.md)选择阶段，在[实施清单](../plans/implementation.md)核对输入和验收。

## 领域契约

| 领域 | 编号 |
|---|---|
| [资源所有权与借用](gpu/resource-ownership.md) | GRO |
| [提交、完成与安全回收](gpu/submission-retirement.md) | GSR |
| [命令录制与资源状态](gpu/command-recording.md) | GCR |
| [内存、上传与回读](gpu/memory-transfer.md) · [传输公共 API](gpu/transfer-api.md) | GMT |
| [新纹理分批初始化](gpu/texture-upload.md) | v0.92.0 |
| [设备能力查询与光栅状态](gpu/capabilities-raster.md) | v0.85.0 阶段 1 |
| [纹理视图、采样与反射](gpu/texture-sampling.md) | v0.85.0 阶段 2 |
| [纹理格式与压缩块传输](gpu/texture-blocks.md) | v0.85.0 阶段 7 |
| [绑定与管线对象](gpu/binding-pipeline.md) | GBP |
| [帧与呈现](gpu/frame-presentation.md) | GFP |
| [M3 呈现公共 API](gpu/presentation-api.md) | 050–062 调用方式与 [063 验收范围](../records/gpu-graph.md#063-跨平台呈现与关闭) |
| [着色器基础与语言](rendering/shader.md) | GSH / GSL |
| [Shader Library 归档与交付](rendering/shader-library.md) | GSH19–31、38–40 |
| [Shader Tools 公共 API 与接入边界](rendering/shader-tools-api.md) | 086–090 的宿主调用路径 |
| [渲染图](rendering/render-graph.md) | GRG |
| [材质系统](rendering/material.md) | GMS |
| [标准材质覆盖率、面向与坐标](rendering/standard-materials.md) | v0.94.0 统一更新 |
| [无设备材质布局](rendering/material-layout.md) | v0.85.0 阶段 3 |
| [预烘焙 GPU 动画采样](rendering/baked-animation.md) | 可选蒙皮路径 |
| [预烘焙顶点动画](rendering/vertex-animation.md) | 候选，远景实例合批 |
| [场景同步与快照](rendering/render-scene.md) | GSC |
| [渲染管线与视图](rendering/render-pipeline.md) | GRP |
| [宿主窗口与平台适配](integration/window-platform.md) | GWP |
| [流式资源与驻留反馈](integration/streaming.md) | GSI |
| [诊断与验收矩阵](diagnostics-testing.md) | GDT |
