<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 实施计划

[路线图](../roadmap.md) · [任务与前置](task-catalog.md) · [阶段证据](../records/acceptance.md)

## Gneiss 交付缺口核对

**GRANIT-216 暂不签发。** [v0.85.0 交接审计](../records/v0.85-audit.md)已复核生产诊断、
基准和七份 SDK。剩余阻塞为 213 的 Web 安装消费。

1. 修复 [Granit 包配置](../../cmake/packaging/GranitConfig.cmake.in)在交叉工具链下查找
   同前缀材质布局包的行为。保留布局签名检查，拒绝缺包、错包和误用宿主库。
2. 用原始 Emscripten 工具链迁移安装前缀，清空消费缓存，只指定 Granit 与 Caors
   包目录。[隔离脚本](../../tests/packaging/isolated.cmake)应直接通过，浏览器运行部署目录。
   保留显式指定布局包的用例，补充默认查找路径回归。
3. 按[交接条件](task-catalog.md#独立构建与交接演练)复核修复后的固定候选，
   区分可复用的历史证据和新制品结果。下游宿主接入由消费方负责。

## 可选工作

- Tracy 的 GT07-B 暂缓。恢复前先处理[时间线探针](../records/gpu-profiling.md#gt07-a-独立时间线探针)
  的反例。已验收的采集与外部抓帧保留各自证据。
- Slang 自定义注解和链接常量等待具体调用需求。已有范围见[Slang 专题验收](../records/slang.md#slang-专题-v059-范围索引)。
  资产关联与发布事务由宿主负责。
- 060、091、092、093 的依赖和可选边界见[任务目录](task-catalog.md#如何读表)。
