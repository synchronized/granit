<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 重建目标设计

这里维护从 Granit 开发准备包 v0.269 提取的目标契约。该编号标识设计来源。
当前可用接口见[文档中心](../README.md)，已交付版本见[版本与验收](../versions/README.md)。
项目内部从本索引进入，无需准备包所在目录。领域页面维护行为，任务编号关联范围和验收证据。

## 从哪里开始

1. [架构与公共边界](architecture.md)说明分层、所有权、后端和公共符号。
2. [重建策略与审计](reconstruction.md)说明现有模块处置、复用限制和数据保护。
3. [Caors 接入](caors-integration.md)与[构建和平台](build-platform.md)说明消费和交接条件。
4. 从[公共 API 使用与验收](public-api.md)走读[设备启动与退出](gpu/device-api.md)和[资源创建、借用与提交](gpu/resource-api.md)。无窗口消费者已覆盖绘制、计算与回读。窗口来源、能力查询、交换链配置、呈现和[帧租约](gpu/presentation-api.md#058059-帧上下文与租约)已接入。
5. 按[路线图](../roadmap.md)选择阶段，在[实施清单](../implementation.md)核对输入和验收。

## 领域契约

| 领域 | 编号 |
|---|---|
| [资源所有权与借用](gpu/resource-ownership.md) | GRO |
| [提交、完成与安全回收](gpu/submission-retirement.md) | GSR |
| [命令录制与资源状态](gpu/command-recording.md) | GCR |
| [内存、上传与回读](gpu/memory-transfer.md) · [传输公共 API 与草案](gpu/transfer-api.md) | GMT |
| [绑定与管线对象](gpu/binding-pipeline.md) | GBP |
| [帧与呈现](gpu/frame-presentation.md) | GFP |
| [M3 呈现公共 API](gpu/presentation-api.md) | 050–063 调用方式与待验证条件 |
| [着色器基础与语言](rendering/shader.md) | GSH / GSL |
| [渲染图](rendering/render-graph.md) | GRG |
| [材质系统](rendering/material.md) | GMS |
| [场景同步与快照](rendering/render-scene.md) | GSC |
| [渲染管线与视图](rendering/render-pipeline.md) | GRP |
| [宿主窗口与平台适配](integration/window-platform.md) | GWP |
| [流式资源与驻留反馈](integration/streaming.md) | GSI |
| [诊断与验收矩阵](diagnostics-testing.md) | GDT |

## 现有产品的实验与重建边界

### Resource Table 何时适合扩大使用范围

[现有实验性接口](../reference/resource-table.md)已经提供资源索引能力。
将它推广为更多材质的默认路径前，应以相同的场景、设备和画面结果比较两种绑定方式。
[首轮压力对照](../versions/v0.61.0-acceptance.md)提供了测量起点。

- 固定材质数量、纹理分布与更新频率，分别记录绑定创建、更新、切换的 CPU 成本和 GPU 帧耗时。
- 在资源仍被 GPU 使用时销毁并重建资源，验证旧索引不会访问复用后的槽位。
- 在不支持原生资源表的设备上验证传统 Bind Group 回退，记录缺少回退变体时的失败行为。

只有真实负载的收益可重复、生命周期安全且目标设备覆盖明确后，才重新评估默认路径。
