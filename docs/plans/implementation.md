<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 实施计划

[路线图](../roadmap.md) · [任务与前置](task-catalog.md) · [阶段证据](../records/acceptance.md)

[v0.95.0 几何属性子集与蒙皮批量上传](../versions/v0.95.0.md)已完成本地开发验收。

[v0.94.0 标准材质更新与运行时效率](../versions/v0.94.0.md)已完成 P1–P7 本地开发验收，蒙皮和查看器专项见版本页。

[v0.93.0 分阶段计划](../versions/v0.93.0.md#实施计划)已完成 P1–P7 本地开发验收，发布证据见版本页。

[v0.92.0 分阶段计划](../versions/v0.92.0.md#实施计划)已完成，覆盖新纹理分批初始化、异步请求和双端查看器验收。

[v0.91.0 分阶段计划](../versions/v0.91.0.md#实施计划)已完成，覆盖逐槽采样、多级纹理和失败回退。

## Gneiss 交付缺口核对

v0.86.0 发布源码已通过 [GRANIT-216 独立交付复核](../records/v0.86-audit.md)。
该版本迁移 Web SDK 后可自动发现同包的材质布局配置。下游集成由消费方负责。

[当前开发分支](../guides/build.md#选择源码入口)已升级 Caors 和 CaorsBuild。
后续交付按新候选的实际版本锁复核，不能沿用 v0.86.0 的制品结论。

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
