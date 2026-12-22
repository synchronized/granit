<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 实施计划

[路线图](../roadmap.md) · [任务与前置](task-catalog.md) · [阶段证据](../records/acceptance.md)

## 通用渲染能力

按[v0.85.0 分阶段开发计划](reusable-rendering.md)推进。GPU-Q 和 GPU-R 已接入两个后端。
GPU-T 的[双端像素复验](../records/device.md#镜像斜面像素复验)已覆盖镜像、斜率和钳制。
阶段 2 的[视图与反射](../design/gpu/texture-sampling.md)已贯通双端采样、绑定和归档。
阶段 3 已接入[无设备材质布局](../design/rendering/material-layout.md)。阶段 4 已加入[增量复用和批处理](../reference/shader-tools.md#缓存与运行库交接)。
阶段 5 已接入[标准效果复用](../reference/standard.md#从自定义-shader-复用计算)。
可选离线工具的范围见[阶段 6](reusable-rendering.md#阶段-6--可选宿主工具)。
阶段 7 已纳入本版，[压缩纹理调用方 API](../design/gpu/texture-blocks.md)待评审。
下列交接复验独立跟踪。

## Gneiss 交付缺口核对

**GRANIT-216 暂不签发。** [v0.82.0 审计](../records/v0.82-audit.md)发现的生产诊断缺口
已在后续源码中补齐，见 [007 复验](../records/diagnostics.md#007-生产诊断)。

在包含修复的固定候选上，按[交接条件](task-catalog.md#独立构建与交接演练)核对
023、024、200、201、203、204 的回归结果，复跑受影响的基准和同轮 SDK 隔离消费。
记录可复用的证据及适用范围，核实依赖、许可和制品摘要后再决定是否签发。

下游宿主接入由消费方负责。

## 可选工作

- Tracy 的 GT07-B 暂缓。恢复前先处理[时间线探针](../records/gpu-profiling.md#gt07-a-独立时间线探针)
  的反例。已验收的采集与外部抓帧保留各自证据。
- Slang 自定义注解和链接常量等待具体调用需求。已有范围见[Slang 专题验收](../records/slang.md#slang-专题-v059-范围索引)。
  资产关联与发布事务由宿主负责。
- 060、091、092、093 的依赖和可选边界见[任务目录](task-catalog.md#如何读表)。
