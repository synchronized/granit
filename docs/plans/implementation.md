<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 实施计划

[路线图](../roadmap.md) · [任务与前置](task-catalog.md) · [阶段证据](../records/acceptance.md)

## Gneiss 交付缺口核对

**GRANIT-216 等待固定候选复验。** [v0.85.0 交接审计](../records/v0.85-audit.md)发现
Web 安装消费缺口。[本地复验](../records/delivery.md#213-web-布局包查找)覆盖了源码修复，
已公开归档仍按[构建指南](../guides/build.md)显式指定布局包。

1. 以包含修复的同一提交生成候选源码与 SDK，按[交接条件](task-catalog.md#独立构建与交接演练)
   核对版本、依赖和制品，区分可复用的历史证据与新候选结果。
2. 对新 Web 归档运行[隔离脚本](../../tests/packaging/isolated.cmake)，
   使用原始 Emscripten 工具链，不指定布局目录，复验迁移、链接和浏览器部署。
   下游宿主接入由消费方负责。

## Shader 目标选择

[格式操作表与存储](../design/module-boundaries.md)按构建目标选择。跨目标诊断使用
[离线阶段与反射查询](../reference/shader-tools.md#离线读取阶段)。
[运行时](../reference/gpu.md#选择着色器)完整校验归档，只保留当前目标的代码和反射。

[宿主命令](../guides/build.md#着色器编译命令)复用编译 API。标准程序清单由标准效果维护，
[双目标回归制品](../guides/build.md#双目标回归制品)由测试侧生成。

## 可选工作

- Tracy 的 GT07-B 暂缓。恢复前先处理[时间线探针](../records/gpu-profiling.md#gt07-a-独立时间线探针)
  的反例。已验收的采集与外部抓帧保留各自证据。
- Slang 自定义注解和链接常量等待具体调用需求。已有范围见[Slang 专题验收](../records/slang.md#slang-专题-v059-范围索引)。
  资产关联与发布事务由宿主负责。
- 060、091、092、093 的依赖和可选边界见[任务目录](task-catalog.md#如何读表)。
