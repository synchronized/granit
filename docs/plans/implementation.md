<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 实施计划

[路线图](../roadmap.md) · [任务与前置](task-catalog.md) · [阶段证据](../records/acceptance.md)

## Gneiss 交付缺口核对

**GRANIT-216 暂不签发。** [v0.82.0 交接审计](../records/v0.82-audit.md)已核对基准、
隔离消费和分发证据，剩余阻塞是 GRANIT-007 的生产诊断。

1. **007 / GDT07** 明确 Caors 日志接收方的有效期、调用线程和重入约束。
   在 Vulkan、WebGPU 的请求拒绝和异步失败路径保留设备与操作身份，业务结果独立于日志投递。
   验证正常接收、未配置、关闭和队列满时的错误返回、在途资源退休及关闭排空。
2. **216** 在修复后的固定提交上复验 023、024、200、201、203、204 涉及的行为，
   覆盖 Native Vulkan 与真实浏览器 WebGPU。按[交接条件](task-catalog.md#独立构建与交接演练)
   重新核对受影响的基准、同轮安装包和隔离消费者，记录其余证据的复用依据。

下游宿主接入由消费方负责。

## 可选工作

- Tracy 的 GT07-B 暂缓。恢复前先处理[时间线探针](../records/gpu-profiling.md#gt07-a-独立时间线探针)
  的反例。已验收的采集与外部抓帧保留各自证据。
- Slang 自定义注解和链接常量等待具体调用需求。已有范围见[Slang 专题验收](../records/slang.md#slang-专题-v059-范围索引)。
  资产关联与发布事务由宿主负责。
- 060、091、092、093 的依赖和可选边界见[任务目录](task-catalog.md#如何读表)。
