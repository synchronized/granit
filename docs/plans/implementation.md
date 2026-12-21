<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 实施计划

[路线图](../roadmap.md) · [任务与前置](task-catalog.md) · [阶段证据](../records/acceptance.md)

## Gneiss 交付缺口核对

**GRANIT-216 仍待签发。** [v0.81.0 审计](../records/v0.81-audit.md)汇总了
202 的八组前置、203 的故障注入、211 的平台范围及七组候选 SDK。
开发范围与本机复验见 [v0.82.0](../versions/v0.82.0.md)。签发前仍需完成以下工作。

1. **207–210** 在固定候选上保存独立轮次、原始样本、设备和驱动条件。不可测项保留原因。
2. **212、213** 补跑 Linux [隔离消费](../guides/ci.md#独立复核候选-sdk)。
   与 Windows 共享、静态及浏览器验收使用同轮制品，核对共享运行库身份和运行目录。
3. **216** 依照[交接条件](task-catalog.md#独立构建与交接演练)复核提交、依赖、
   许可原文和版权声明，按变更范围记录各前置的复用依据或补测结果。

预发布不自动签发 216。下游宿主接入由消费方负责。

## 可选工作

- Tracy 的 GT07-B 暂缓。恢复前先处理[时间线探针](../records/gpu-profiling.md#gt07-a-独立时间线探针)
  的反例。已验收的采集与外部抓帧保留各自证据。
- Slang 自定义注解和链接常量等待具体调用需求。已有范围见[Slang 专题验收](../records/slang.md#slang-专题-v059-范围索引)。
  资产关联与发布事务由宿主负责。
- 060、091、092、093 的依赖和可选边界见[任务目录](task-catalog.md#如何读表)。
