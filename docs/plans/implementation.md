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

[格式操作表与存储](../design/module-boundaries.md)先保留 CPU 库现有的显式跨目标查询。
设备仍按构建目标选择固定操作表。后续按消费方迁移顺序推进。

1. 已提供[离线阶段与反射查询](../reference/shader-tools.md#离线读取阶段)，
   [双目标对照](../records/diagnostics.md#离线阶段查询复验)覆盖当前 CPU 库。
2. 将跨目标诊断移到宿主。运行库加载时完整校验归档，只为所选目标保留代码和反射。
   没有匹配目标时明确失败。损坏的异端载荷仍须整批拒绝，热更新失败保留旧快照。
3. 迁移材质、标准效果、示例和双端测试。用实际错误格式的原生视图验证设备拒绝路径，
   对照单端与双端归档的绘制结果、载荷分配和寿命。保持无设备加载和设备独立保活。
4. 通用编译命令复用宿主 API，分离标准程序清单与回归样本生成。按独立消费场景验收。

## 可选工作

- Tracy 的 GT07-B 暂缓。恢复前先处理[时间线探针](../records/gpu-profiling.md#gt07-a-独立时间线探针)
  的反例。已验收的采集与外部抓帧保留各自证据。
- Slang 自定义注解和链接常量等待具体调用需求。已有范围见[Slang 专题验收](../records/slang.md#slang-专题-v059-范围索引)。
  资产关联与发布事务由宿主负责。
- 060、091、092、093 的依赖和可选边界见[任务目录](task-catalog.md#如何读表)。
