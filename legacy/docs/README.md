<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 历史文档

> 本目录对应独立构建的旧版 SDK。[返回当前文档](../../docs/README.md)。

这里是 Granit 教程、操作指南、参考资料、架构说明和目标设计的统一入口。根 README 只负责项目
介绍与快速开始；具体事实以本页链接的对应文档为准。教程用于从零完成完整目标，指南用于解决已知
任务，参考文档用于查询当前 API、格式和行为契约。

## 推荐阅读顺序

### 从零构建渲染程序

1. [教程系列说明](tutorials/README.md)
2. [纹理立方体](tutorials/01-cube.md)
3. [PBR 资产与参考渲染管线](tutorials/02-pbr-assets.md)
4. [实例绘制](tutorials/03-instancing.md)
5. [Raymarch](tutorials/04-raymarch.md)
6. [Metaballs](tutorials/05-metaballs.md)
7. [GPU Marching Cubes](tutorials/06-marching-cubes.md)
8. [Deferred Rendering](tutorials/07-deferred.md)
9. [SDL3 + ImGui 集成](tutorials/08-sdl-imgui.md)
10. [运行跨后端 Model Viewer](guides/model-viewer.md)

### 使用核心 Renderer

1. [构建与安装](guides/build.md)
2. [Renderer](reference/renderer.md)
3. [公共 API 稳定等级](reference/api-stability.md)
4. [资源类型](reference/resource-types.md)
5. [Command Recorder](reference/command-recorder.md)
6. [Frame 与命令录制分层](concepts/frame-and-command-lifecycle.md)
6. [Frame Context](reference/frame-context.md)
7. [线程安全](reference/thread-safety.md)
8. [公共 Render Graph（实验性）](reference/render-graph.md)

### 理解高级渲染层

1. [架构与 ABI](concepts/architecture.md)
2. [Render Pipeline](reference/render-pipeline.md)
3. [Material](reference/material.md)
4. [Scene Snapshot](reference/scene-snapshot.md)
5. [运行跨后端 Model Viewer](guides/model-viewer.md)

### 参与开发

1. [开发规范](guides/development.md)
2. [项目文档规范](../../DOCUMENTATION_GUIDE.md)
3. [路线图](roadmap.md)
4. [重建目标设计](../../docs/design/README.md)与[实施清单](../../docs/plans/implementation.md)
5. [版本与验收](versions/README.md)
6. [第三方依赖](../../3rd/README.md)

## 操作指南

指南面向已经了解目标的使用者，重点是构建、集成、迁移、验证和排错步骤；不承担完整入门教程或
逐项 API 定义。

- [构建、测试、安装与 CMake 集成](guides/build.md)
- [第三方依赖与缓存](guides/third-party-dependencies.md)
- [Vulkan Runtime Bundle 部署](guides/vulkan-runtime-bundle.md)
- [CI 与验证](guides/ci.md)
- [发布验收](guides/release.md)
- [版本迁移指南索引](guides/migrations.md)
- [从 0.33 迁移到 0.34](guides/migrate-0.33-to-0.34.md)
- [示例程序及运行方式](guides/examples.md)
- [运行跨后端模型查看器](guides/model-viewer.md)
- [运行浏览器 WebGPU 平台 Smoke](guides/webgpu-browser-example.md)
- [异步回读与 Pipeline 预热](guides/async-readback-and-pipeline-warmup.md)
- [纹理同步回读](guides/texture-readback.md)
- [Frame Trace 诊断](guides/frame-trace.md)

## 教程

教程以八个完整的可运行目标介绍低层 Renderer、高级 Render Pipeline、图形特性与第三方集成。
章节顺序、配套源码和平台验证范围统一由教程系列说明维护；完整应用进入 Samples，API 细节以
对应 Reference 为准。

- [教程系列说明](tutorials/README.md)
- [01：纹理立方体](tutorials/01-cube.md)
- [02：PBR 资产与参考渲染管线](tutorials/02-pbr-assets.md)
- [03：实例绘制](tutorials/03-instancing.md)
- [04：Raymarch](tutorials/04-raymarch.md)
- [05：Metaballs](tutorials/05-metaballs.md)
- [06：GPU Marching Cubes](tutorials/06-marching-cubes.md)
- [07：Deferred Rendering](tutorials/07-deferred.md)
- [08：SDL3 + ImGui](tutorials/08-sdl-imgui.md)

## API 与行为参考

参考文档是当前行为、格式、所有权和限制的权威来源，通常不提供从零开始的完整操作流程。

### 核心与数学

- [版本与兼容策略](reference/compatibility.md)
- [公共 API 稳定等级](reference/api-stability.md)
- [稳定候选契约证据](reference/stable-candidate-evidence.md)
- [核心 C API 所有权、错误与扩展契约](reference/c-api-contract.md)
- [Renderer 生命周期与诊断](reference/renderer.md)
- [Renderer 后端能力矩阵](reference/backend-capabilities.md)
- [公共数学值类型与最小运算](reference/math-types.md)
- [坐标系统约定](reference/coordinates.md)
- [公开对象线程安全矩阵](reference/thread-safety.md)

### GPU 资源

- [资源类型总览](reference/resource-types.md)
- [Resource Table（实验性）](reference/resource-table.md)
- [Buffer](reference/buffer.md)
- [Readback Batch](reference/readback-batch.md)
- [Texture 与 Texture View](reference/texture.md)
- [Texture Asset Manifest](reference/texture-asset.md)
- [Sampler](reference/sampler.md)
- [Render Target Attachment](reference/render-target.md)

### 命令与 Pipeline

- [AssetTools SDK](reference/asset-tools.md)
- [Shader 工具链包清单](reference/shader-toolchain-package.md)
- [Command Recorder](reference/command-recorder.md)
- [Frame Context](reference/frame-context.md)
- [Timestamp Query](reference/timestamp-query.md)
- [Shader Module](reference/shader.md)
- [Shader Library](reference/shader-library.md)
- [Graphics 与 Compute Pipeline](reference/pipeline.md)
- [Upload Batch](reference/upload-batch.md)

### 高级 Render Pipeline component

- [RenderPipeline component 契约](reference/render-pipeline-contract.md)
- [Environment Map 与 GRENV v3](reference/environment-map.md)
- [Mesh](reference/mesh.md)
- [Material](reference/material.md)
- [Scene Snapshot](reference/scene-snapshot.md)
- [Render Pipeline](reference/render-pipeline.md)
- [Canvas Draw List](reference/canvas-draw-list.md)
- [Debug Draw List](reference/debug-draw-list.md)
- [Text Draw List](reference/text-draw-list.md)

### 窗口输出

- [Window 与输入契约](reference/window-input-contract.md)
- [Window component](reference/window.md)
- [Window 输入](reference/input.md)
- [Surface](reference/surface.md)
- [Swapchain](reference/swapchain.md)
- [SDL3 与 GLFW 窗口接入](guides/window-library-integration.md)
- [SDL3 与 ImGui Integration](reference/third-party-integrations.md)

## 架构与原理

- [总体架构、ABI 与渲染分层](concepts/architecture.md)
- [Frame、Frame Context 与 Command Recorder 分层](concepts/frame-and-command-lifecycle.md)
- [Vulkan Loader、Instance 与后端边界](concepts/vulkan-backend.md)
- [第三方 UI 与字体适配边界](concepts/third-party-ui-adapter-boundary.md)
- [分阶段路线图](roadmap.md)

## 设计、版本与历史

- [目标设计](../../docs/design/README.md)与[架构决策](decisions/README.md)
- [公共 API 使用与验收](../../docs/design/public-api.md) · [设备候选接口](../../docs/design/gpu/device-api.md) · [资源候选接口](../../docs/design/gpu/resource-api.md)
- [变更记录](../../CHANGELOG.md)与[版本验收索引](versions/README.md)
- [版本验收模板](templates/version-acceptance.md)与[性能结果](../benchmarks/results/README.md)
- [整理前的计划与过程记录](https://github.com/synchronized/granit/tree/2b9a6fd55a21ca07dc1b0bd7d3ba97cc6853647a/docs)
- [切换前审计](reconstruction-audit.md)
- [发行线工程约束](engineering.md)
