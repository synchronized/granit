<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 版本与验收

版本页记录交付范围，验收页保留当时的环境、结果和限制。发布列采用 GitHub Release 的 UTC 日期，
不代表每项测试或下载复核都已通过。“—”表示未单列对应文档。早期版本可查阅[变更记录](../../../CHANGELOG.md)
和[历史专项记录](https://github.com/synchronized/granit/tree/2b9a6fd55a21ca07dc1b0bd7d3ba97cc6853647a/docs/records)。

## 版本索引

| 版本 | 范围 | 验收证据 | 发布 |
|---|---|---|---|
| v0.74.1 | [对象 ID Pipeline 生命周期修复](v0.74.1.md) | [验收](v0.74.1-acceptance.md) | [已发布 · 2026-11-21](https://github.com/synchronized/granit/releases/tag/v0.74.1) |
| v0.74.0 | [对象 ID 输出与异步像素拾取](v0.74.0.md) | [验收](v0.74.0-acceptance.md) | [已发布 · 2026-11-21](https://github.com/synchronized/granit/releases/tag/v0.74.0) |
| v0.73.2 | [标准 PBR 阴影接收修复](v0.73.2.md) | [验收](v0.73.2-acceptance.md) | [已发布 · 2026-11-20](https://github.com/synchronized/granit/releases/tag/v0.73.2) |
| v0.73.1 | [公共 PBR 资产同步修复](v0.73.1.md) | [验收](v0.73.1-acceptance.md) | [已发布 · 2026-11-20](https://github.com/synchronized/granit/releases/tag/v0.73.1) |
| v0.73.0 | [Renderable 阴影控制](v0.73.0.md) | [验收](v0.73.0-acceptance.md) | [已发布 · 2026-11-20](https://github.com/synchronized/granit/releases/tag/v0.73.0) |
| v0.72.0 | [构建组织与 RenderPipeline 计时可靠性](v0.72.0.md) | [构建](v0.72.0-acceptance.md)、[计时](v0.72.0-timestamp-acceptance.md) | 未单独发布 |
| v0.71.0 | [公共 Render Graph API](v0.71.0.md) | [验收](v0.71.0-acceptance.md) | [已发布 · 2026-10-31](https://github.com/synchronized/granit/releases/tag/v0.71.0) |
| v0.70.0 | [Window 原生句柄与 Surface 解耦](v0.70.0.md) | [验收](v0.70.0-acceptance.md) | [已发布 · 2026-10-28](https://github.com/synchronized/granit/releases/tag/v0.70.0) |
| v0.69.0 | [跨工具链验收与本地长测](v0.69.0.md) | [验收](v0.69.0-acceptance.md) | [已发布 · 2026-10-25](https://github.com/synchronized/granit/releases/tag/v0.69.0) |
| v0.68.1 | [独立 Consumer 与测试依赖构建修复](v0.68.1.md) | [验收](v0.68.1-acceptance.md) | [已发布 · 2026-10-20](https://github.com/synchronized/granit/releases/tag/v0.68.1) |
| v0.68.0 | [测试依赖获取与父项目兼容性收敛](v0.68.0.md) | [验收](v0.68.0-acceptance.md) | [已发布 · 2026-10-20](https://github.com/synchronized/granit/releases/tag/v0.68.0) |
| v0.67.0 | [AssetTools Consumer 与资产验证闭环](v0.67.0.md) | [验收](v0.67.0-acceptance.md) | [已发布 · 2026-10-19](https://github.com/synchronized/granit/releases/tag/v0.67.0) |
| v0.66.1 | [Linux Runtime 缓存恢复修复](v0.66.1.md) | [验收](v0.66.1-acceptance.md) | [已发布 · 2026-10-18](https://github.com/synchronized/granit/releases/tag/v0.66.1) |
| v0.66.0 | [发布收口与 Runtime 缓存验证](v0.66.0.md) | [验收](v0.66.0-acceptance.md) | [已发布 · 2026-10-18](https://github.com/synchronized/granit/releases/tag/v0.66.0) |
| v0.65.0 | [示例第三方依赖缓存收敛](v0.65.0.md) | [验收](v0.65.0-acceptance.md) | [已发布 · 2026-10-17](https://github.com/synchronized/granit/releases/tag/v0.65.0) |
| v0.64.0 | [ImGui 输入适配与 Window 解耦](v0.64.0.md) | [验收](v0.64.0-acceptance.md) | 未单独发布 |
| v0.63.0 | [Vertex Streams 与 PBR 顶点属性验证](v0.63.0.md) | [验收](v0.63.0-acceptance.md) | [已发布 · 2026-10-16](https://github.com/synchronized/granit/releases/tag/v0.63.0) |
| v0.62.0 | [交互式图形特性教程](v0.62.0.md) | [验收](v0.62.0-acceptance.md) | [已发布 · 2026-10-15](https://github.com/synchronized/granit/releases/tag/v0.62.0) |
| v0.61.0 | [Resource Table 实际 Shader 采样与多材质场景](v0.61.0.md) | [专项](v0.61.0-acceptance.md) | [已发布 · 2026-10-14](https://github.com/synchronized/granit/releases/tag/v0.61.0) |
| v0.60.0 | [Resource Table 材质契约与真实压力](v0.60.0.md) | [验收](v0.60.0-acceptance.md) | [已发布 · 2026-10-12](https://github.com/synchronized/granit/releases/tag/v0.60.0) |
| v0.59.0 | [Resource Table 实验性 API](v0.59.0.md) | [验收](v0.59.0-acceptance.md) | [已发布 · 2026-10-12](https://github.com/synchronized/granit/releases/tag/v0.59.0) |
| v0.58.0 | [后端诊断闭环与硬件捕获](v0.58.0.md) | [验收](v0.58.0-acceptance.md) | [已发布 · 2026-10-12](https://github.com/synchronized/granit/releases/tag/v0.58.0) |
| v0.57.0 | [诊断硬化与跨后端回归](v0.57.0.md) | [验收](v0.57.0-acceptance.md) | [已发布 · 2026-10-08](https://github.com/synchronized/granit/releases/tag/v0.57.0) |
| v0.56.0 | [帧诊断与 RenderDoc 协作](v0.56.0.md) | [验收](v0.56.0-acceptance.md) | [已发布 · 2026-10-08](https://github.com/synchronized/granit/releases/tag/v0.56.0) |
| v0.55.0 | [Bindless 真实压力与边界复评](v0.55.0.md) | [验收](v0.55.0-acceptance.md) | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.55.0) |
| v0.54.0 | [Vulkan Bindless 准入验证](v0.54.0.md) | [验收](v0.54.0-acceptance.md) | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.54.0) |
| v0.53.0 | [Bindless 能力探针与 Resource Table 原型](v0.53.0.md) | 专项见版本页 | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.53.0) |
| v0.52.0 | [真实绑定压力与 Resource Table 闸门](v0.52.0.md) | 专项见版本页 | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.52.0) |
| v0.51.0 | [RenderPipeline 契约与真实 Consumer](v0.51.0.md) | — | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.51.0) |
| v0.50.0 | [公共 API/ABI 稳定候选审计](v0.50.0.md) | — | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.50.0) |
| v0.49.0 | [异步回读契约与诊断](v0.49.0.md) | — | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.49.0) |
| v0.48.0 | [Runtime Consumer 与图形能力验证](v0.48.0.md) | — | [已发布 · 2026-10-07](https://github.com/synchronized/granit/releases/tag/v0.48.0) |
| v0.47.0 | [Vulkan Runtime Bundle 与验证层交付](v0.47.0.md) | — | [已发布 · 2026-10-06](https://github.com/synchronized/granit/releases/tag/v0.47.0) |
| v0.46.0 | [WebGPU 浏览器生命周期与跨平台可靠性](v0.46.0.md) | — | [已发布 · 2026-10-06](https://github.com/synchronized/granit/releases/tag/v0.46.0) |
| v0.45.0 | [教程能力矩阵与图形特性探针](v0.45.0.md) | [验收](v0.45.0-acceptance.md) | [已发布 · 2026-10-05](https://github.com/synchronized/granit/releases/tag/v0.45.0) |
| v0.44.0 | [独立纹理变体上传](v0.44.0.md) | [验收](v0.44.0-acceptance.md) | [已发布 · 2026-09-30](https://github.com/synchronized/granit/releases/tag/v0.44.0) |
| v0.43.0 | [Gneiss PBR 兼容性审计](v0.43.0.md) | — | [已发布 · 2026-09-29](https://github.com/synchronized/granit/releases/tag/v0.43.0) |
| v0.42.0 | [Model Viewer 架构与跨平台收敛](v0.42.0.md) | — | [已发布 · 2026-09-29](https://github.com/synchronized/granit/releases/tag/v0.42.0) |
| v0.41.0 | [标准 PBR 材质正确性](v0.41.0.md) | 专项见版本页 | [已发布 · 2026-09-29](https://github.com/synchronized/granit/releases/tag/v0.41.0) |
| v0.40.0 | [Deferred 与多 Pass 渲染验证](v0.40.0.md) | 专项见版本页 | [已发布 · 2026-09-28](https://github.com/synchronized/granit/releases/tag/v0.40.0) |
| v0.39.0 | [统一示例基础与动态 GPU 工作流](v0.39.0.md) | 专项见版本页 | [已发布 · 2026-09-28](https://github.com/synchronized/granit/releases/tag/v0.39.0) |
| v0.38.0 | — | [验收](v0.38.0-acceptance.md) | [已发布 · 2026-09-28](https://github.com/synchronized/granit/releases/tag/v0.38.0) |
| v0.37.0 | — | [验收](v0.37.0-acceptance.md) | [已发布 · 2026-09-25](https://github.com/synchronized/granit/releases/tag/v0.37.0) |
| v0.36.0 | — | [验收](v0.36.0-acceptance.md) | [已发布 · 2026-09-25](https://github.com/synchronized/granit/releases/tag/v0.36.0) |
| v0.35.0 | — | [验收](v0.35.0-acceptance.md) | [已发布 · 2026-09-25](https://github.com/synchronized/granit/releases/tag/v0.35.0) |
| v0.34.0 | — | [验收](v0.34.0-acceptance.md) | [已发布 · 2026-09-25](https://github.com/synchronized/granit/releases/tag/v0.34.0) |
| v0.33.0 | — | [验收](v0.33.0-acceptance.md) | [已发布 · 2026-09-25](https://github.com/synchronized/granit/releases/tag/v0.33.0) |
| v0.32.0 | — | [验收](v0.32.0-acceptance.md) | [已发布 · 2026-09-25](https://github.com/synchronized/granit/releases/tag/v0.32.0) |
| v0.31.0 | — | [验收](v0.31.0-acceptance.md) | [已发布 · 2026-09-25](https://github.com/synchronized/granit/releases/tag/v0.31.0) |
| v0.30.0 | — | — | [已发布 · 2026-09-24](https://github.com/synchronized/granit/releases/tag/v0.30.0) |
| v0.29.1 | — | — | [已发布 · 2026-09-23](https://github.com/synchronized/granit/releases/tag/v0.29.1) |
| v0.29.0 | — | [验收](v0.29.0-acceptance.md) | [已发布 · 2026-09-23](https://github.com/synchronized/granit/releases/tag/v0.29.0) |
| v0.28.1 | — | — | [已发布 · 2026-09-23](https://github.com/synchronized/granit/releases/tag/v0.28.1) |
| v0.28.0 | — | — | [已发布 · 2026-09-22](https://github.com/synchronized/granit/releases/tag/v0.28.0) |
| v0.27.0 | — | — | [已发布 · 2026-09-21](https://github.com/synchronized/granit/releases/tag/v0.27.0) |
| v0.25.0 | — | [验收](v0.25.0-acceptance.md) | [已发布 · 2026-09-16](https://github.com/synchronized/granit/releases/tag/v0.25.0) |
| v0.24.0 | — | [验收](v0.24.0-acceptance.md)、[跨平台](v0.24.0-cross-platform-acceptance.md) | [已发布 · 2026-09-15](https://github.com/synchronized/granit/releases/tag/v0.24.0) |
| v0.23.0 | — | [验收](v0.23.0-acceptance.md) | [已发布 · 2026-09-14](https://github.com/synchronized/granit/releases/tag/v0.23.0) |
| v0.22.0 | — | [验收](v0.22.0-acceptance.md) | [已发布 · 2026-09-13](https://github.com/synchronized/granit/releases/tag/v0.22.0) |
| v0.21.0 | — | [验收](v0.21.0-acceptance.md) | [已发布 · 2026-09-13](https://github.com/synchronized/granit/releases/tag/v0.21.0) |
| v0.20.0 | — | [验收](v0.20.0-acceptance.md) | [已发布 · 2026-09-09](https://github.com/synchronized/granit/releases/tag/v0.20.0) |
| v0.19.0 | — | [验收](v0.19.0-acceptance.md) | [已发布 · 2026-09-07](https://github.com/synchronized/granit/releases/tag/v0.19.0) |
| v0.18.0 | — | [验收](v0.18.0-acceptance.md) | [已发布 · 2026-09-06](https://github.com/synchronized/granit/releases/tag/v0.18.0) |
| v0.17.0 | — | [验收](v0.17.0-acceptance.md) | [已发布 · 2026-09-06](https://github.com/synchronized/granit/releases/tag/v0.17.0) |
| v0.16.0 | — | [验收](v0.16.0-acceptance.md) | [已发布 · 2026-09-06](https://github.com/synchronized/granit/releases/tag/v0.16.0) |
| v0.15.0 | — | [验收](v0.15.0-acceptance.md) | [已发布 · 2026-09-06](https://github.com/synchronized/granit/releases/tag/v0.15.0) |
| v0.14.0 | — | [验收](v0.14.0-acceptance.md) | [已发布 · 2026-09-06](https://github.com/synchronized/granit/releases/tag/v0.14.0) |
| v0.13.0 | — | [验收](v0.13.0-acceptance.md) | [已发布 · 2026-09-06](https://github.com/synchronized/granit/releases/tag/v0.13.0) |
| v0.12.0 | — | [验收](v0.12.0-acceptance.md) | [已发布 · 2026-09-06](https://github.com/synchronized/granit/releases/tag/v0.12.0) |
| v0.11.0 | — | [验收](v0.11.0-acceptance.md) | [已发布 · 2026-09-05](https://github.com/synchronized/granit/releases/tag/v0.11.0) |
| v0.10.0 | — | — | [已发布 · 2026-09-05](https://github.com/synchronized/granit/releases/tag/v0.10.0) |
| v0.9.0 | — | — | [已发布 · 2026-09-05](https://github.com/synchronized/granit/releases/tag/v0.9.0) |
| v0.8.0 | — | — | [已发布 · 2026-09-05](https://github.com/synchronized/granit/releases/tag/v0.8.0) |
| v0.7.0 | — | [验收](v0.7.0-acceptance.md) | [已发布 · 2026-09-05](https://github.com/synchronized/granit/releases/tag/v0.7.0) |
| v0.6.0 | — | [验收](v0.6.0-acceptance.md) | [已发布 · 2026-09-05](https://github.com/synchronized/granit/releases/tag/v0.6.0) |
| v0.5.0 | — | [验收](v0.5.0-acceptance.md) | [已发布 · 2026-09-04](https://github.com/synchronized/granit/releases/tag/v0.5.0) |
| v0.4.0 | — | [验收](v0.4.0-acceptance.md) | [已发布 · 2026-09-03](https://github.com/synchronized/granit/releases/tag/v0.4.0) |
| v0.3.0 | — | — | [已发布 · 2026-08-26](https://github.com/synchronized/granit/releases/tag/v0.3.0) |
| v0.2.0 | — | — | [已发布 · 2026-08-24](https://github.com/synchronized/granit/releases/tag/v0.2.0) |
