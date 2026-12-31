<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 分阶段验收记录

这里记录各次验证的提交、环境、结果和限制。历史命令仅供复现，当下操作见[验证指南](../guides/ci.md)。
查待办用[活动清单](../plans/implementation.md)，查发布结果用[版本索引](../versions/README.md)。

## 预烘焙顶点动画原型

2026-12-31，两次隔离实验。下列结果仅适用于各自的原型，v0.98.0 未提供顶点动画接口。

### 远景合批与开销

Windows、Intel UHD 630、Vulkan，Gneiss `5bdf06d4` 骑士场景，960×600，立即呈现，
开启跨帧重叠。在原有 v0.97.0 依赖上链接 Granit `81462676` 的场景、绘制和 Forward
相关实现。千人替换 876 个二级实例，万人替换 9962 个三级实例，其余保持骨骼蒙皮。
相同网格按原始顶点属性与蒙皮绑定去重。64 帧独立网格按最近帧分桶，
骨骼与共享顶点按实例线性插值。共享路径临时借用关节字段标记顶点和模式。

每轮预热 8 帧、计时 60 帧。万人骨骼与共享顶点各七轮，其余各三轮。
下表取各轮中位数的中位数，单位毫秒。批次为主视图兼容批次，未累计阴影等通道。
常规距离没有投影物，末列单独延长阴影距离至全员投影。

| 人数 | 方式 | 批次 | GPU 通道合计 | Forward 准备 | 整帧 | 全员投影整帧 |
|---|---|---:|---:|---:|---:|---:|
| 1000 | 骨骼 | 14 | 13.91 | 2.22 | 17.27 | 23.40 |
| 1000 | 独立网格 | 65 | 11.16 | 12.78 | 15.52 | 24.67 |
| 1000 | 共享顶点 | 14 | 14.02 | 2.25 | 17.78 | 27.28 |
| 10000 | 骨骼 | 5 | 13.92 | 4.52 | 16.47 | 21.78 |
| 10000 | 独立网格 | 65 | 10.47 | 18.47 | 26.48 | 34.25 |
| 10000 | 共享顶点 | 5 | 10.81 | 4.86 | 14.84 | 21.03 |

每帧每顶点 48 字节。二级 99 个顶点增加 297 KiB，三级 52 个顶点增加 156 KiB。
数据取自上传前后的逻辑资源字节差，未测物理显存。万人常规距离七轮中六轮整帧改善，
但整帧 P95 的跨轮中位数从 21.25 增至 26.27 毫秒，千人全员投影也出现退化。
不能据此给出统一的切换距离或 WebGPU 性能结论。

### 按索引读取的双端回归

另从 v0.98.0 的 `cc8bee27` 导出源码，在隔离副本内将蒙皮着色器替换为只读缓冲采样。
用 `SV_VertexID` 加实例帧偏移读取位置、法线与切线，复用单帧和双帧偏移编码。
不再从关节编号推导顶点。三顶点测试的两个端点沿 X 和 Z 分别平移
(0.5, −0.25) 和 (−1.5, 0.75)，插值权重为 0.25 和 0.5，目标帧偏移 65539。
索引起点为 1，遮罩使用 16 位索引 (2, 0, 1)，普通实例使用 32 位索引 (1, 2, 0)。

Windows Vulkan 和 Chrome 无头 WebGPU 的 Release 生命周期测试均通过原有图像基线、
阴影、遮罩拾取、拾取深度与跨帧旧快照检查。该组只测平移，没有验证变化的法线与
切线、非零基顶点或真实资产重排。仍借用姿态上传、绑定和实例布局，未验证与骨骼
路径同时使用的正式接口。此原型未测万人性能。

## 烘焙动画采样原型

2026-12-31，基于 `perf/skin-instancing` 的隔离实验副本，正式工作树当时为
`b841bd8a`。Windows、Intel UHD 630、Clang 与 Emscripten Release，Chrome 无头 WebGPU。
一万对象，近景占可见人数的 20%，每人 256 个三角形，远景 16 个。41 关节、四权重，
64 个关键帧加一帧回绕副本。每组预热 8 帧，正反两轮各取 60 帧统计整帧耗时，
各另取 11 帧统计主绘制 GPU 耗时。下表为全可见时的中位数，单位毫秒。

| 后端 | CPU 独立插值整帧 | GPU 独立插值整帧 | 主绘制 GPU 时间变化 |
|---|---:|---:|---:|
| Vulkan | 59.18 | 20.79 | 6.28 → 9.32 |
| WebGPU | 61.81 | 15.91 | 5.25 → 8.87 |

常驻片段首次上传 127,920 字节。全可见时每帧总上传从 20.96 降至 1.28 MB。
两端各自对照 CPU 矩阵插值，整帧点、分数帧、循环边界、近远景多相位共六组颜色回读逐字节一致。
直接选帧在三个分数时间点均产生差异。原型借用关节偏移槽且依赖绘制顺序，
使用 32×16 合成场景，关闭阴影、呈现和计时内回读。未验收真实角色、其他通道或正式实例布局。
[正式实施计划](../plans/implementation.md#预烘焙-gpu-动画采样)另列验收条件。

## 按任务查证据

已知 GRANIT 编号时，先查 [v0.76.0 交接审计](v0.76-audit.md)的[逐项索引](v0.76-audit.md#逐项索引)定位原始基线，
再按下表查复验。任务定义与前置见[任务目录](../plans/task-catalog.md)。
[v0.81.0 交接审计](v0.81-audit.md)汇总阶段矩阵，
[v0.82.0 交接审计](v0.82-audit.md)记录基准、隔离消费和生产诊断缺口，
[v0.85.0 交接审计](v0.85-audit.md)记录诊断复验与 Web 安装消费阻塞。
[v0.86.0 独立交付复核](v0.86-audit.md)记录 GRANIT-216 结论、固定输入及历史证据的适用范围。

| 阶段 | 记录 | 常查项目 |
|---|---|---|
| M0–M2 | [设备与无窗口绘制](device.md) | [025 设备生命周期](device.md#023025-m1-验收) · [048 绘制与计算](device.md#048-无窗口验收) · [设备限制与光栅](device.md#设备限制与光栅状态复验) |
| M3–M5 | [呈现、传输与渲染图](gpu-graph.md) | [063 窗口关闭](gpu-graph.md#063-跨平台呈现与关闭) · [094 便携路径](gpu-graph.md#094-便携路径复验) · [115、118 图诊断](gpu-graph.md#115-与-118-图诊断复验) |
| M6–M8 | [场景、标准效果与独立消费者](rendering.md) | [174 效果与窗口](rendering.md#174-标准效果与窗口组合) · [独立消费者](rendering.md#m8-独立消费者--gsigscgrp) |
| M9 | [诊断与回归](diagnostics.md) · [安装与交接](delivery.md) | [203 故障报告](diagnostics.md#203-无日志故障报告) · [213 父工程消费](delivery.md#213-源码包父工程试验) |

## 按专题查证据

- [v0.89.0 专项验收](../versions/v0.89.0.md#专项验收与限制)覆盖异步请求、双端查看器、队列重试及取消。
- [v0.88.0 专项验收](../versions/v0.88.0.md#专项验收与限制)涵盖标准贴图材质、双端查看器、
  片元代码共享、归档裁剪与优化版 Vulkan 超时复验。
- [v0.87.0 专项验收](../versions/v0.87.0.md#专项验收与限制)涵盖无设备布局、几何上传、
  对象身份反查与 Vulkan 多窗口超时复验。
- 公共接口见[调用与异步等待](public-api.md)。对照设计与实现时查 [v0.79.0 设计审计](design-audit.md)。
- Slang 从[专题范围](slang.md#slang-专题-v059-范围索引)查编号，按需追溯[材质早期实验](material.md)、
  [编译与制品交接](shader-tools.md)和[渲染联调](slang.md)。
- GPU 采集、Tracy 和原生时间线探针见[性能分析专题](gpu-profiling.md)。
- 测试重组前的用例分布见[迁移基线](testing-baseline.md)，迁移结果见 [v0.78.0 专项验收](../versions/v0.78.0.md#专项验收与限制)。

以下保留历史章节锚点，点击标题直接进入对应记录。

## [公共 API 与异步等待](public-api.md)

### [公共 API 版本内验证](public-api.md#公共-api-版本内验证)

### [通用视图迁移复验](public-api.md#通用视图迁移复验)

### [材质发布与异步推进复验](public-api.md#材质发布与异步推进复验)

### [公共 API 一致性复验](public-api.md#公共-api-一致性复验)

### [API-07 协程观察](public-api.md#api-07-协程观察)

### [API-00 使用侧基线](public-api.md#api-00-使用侧基线)

## [Slang 与渲染接口联调](slang.md)

### [阶段 2 纹理采样探针](slang.md#阶段-2-纹理采样探针)

### [Slang 专题 v0.59 范围索引](slang.md#slang-专题-v059-范围索引)

### [Slang 专题本地收口](slang.md#slang-专题本地收口)

### [标准场景透明模式切换](slang.md#标准场景透明模式切换)

### [宿主入口泛型特化](slang.md#宿主入口泛型特化)

### [着色器更新和设备重建](slang.md#着色器更新和设备重建)

### [图形管线整数特化](slang.md#图形管线整数特化)

### [管线特化产物探测](slang.md#管线特化产物探测)

### [Slang 源码泛型特化](slang.md#slang-源码泛型特化)

### [材质数值批量编辑](slang.md#材质数值批量编辑)

### [通用渲染到跨模块消费](slang.md#通用渲染到跨模块消费)

### [渲染图使用侧评审](slang.md#渲染图使用侧评审)

### [公共头与命名基线](slang.md#公共头与命名基线)

## [着色器工具与制品交接](shader-tools.md)

### [跨 Program 材质映射与管线复用](shader-tools.md#跨-program-材质映射与管线复用)

### [绘制预检与模块隔离](shader-tools.md#绘制预检与模块隔离)

### [Shader 资源预算](shader-tools.md#shader-资源预算)

### [阶段制品交接](shader-tools.md#阶段制品交接)

### [Program 编译缓存](shader-tools.md#program-编译缓存)

### [查看器和回归测试分离](shader-tools.md#查看器和回归测试分离)

### [标准 Program 双端像素验收](shader-tools.md#标准-program-双端像素验收)

### [Shader Tools 联合编译](shader-tools.md#shader-tools-联合编译)

### [Shader Tools 构建计划](shader-tools.md#shader-tools-构建计划)

### [Shader Tools Program 配对](shader-tools.md#shader-tools-program-配对)

### [Shader Tools 源码分析](shader-tools.md#shader-tools-源码分析)

### [Shader Tools 会话原型](shader-tools.md#shader-tools-会话原型)

### [Slang 双目标反射与制品打包](shader-tools.md#slang-双目标反射与制品打包)

### [Slang 双目标迁移](shader-tools.md#slang-双目标迁移)

## [材质迁移与 Slang 早期实验](material.md)

### [HLSL 增量编译和材质管线复用](material.md#hlsl-增量编译和材质管线复用)

### [Program 离线 Feature 投影](material.md#program-离线-feature-投影)

### [Alpha Mask 颜色、深度与阴影覆盖](material.md#alpha-mask-颜色深度与阴影覆盖)

### [多个片元入口共用材质参数](material.md#多个片元入口共用材质参数)

### [同族材质资源迁移](material.md#同族材质资源迁移)

### [材质持续资源选择](material.md#材质持续资源选择)

### [Slang 专题 v0.59](material.md#slang-专题-v059)

### [首轮对照（36912658）](material.md#首轮对照36912658)

### [固定版本复验（a109b20a）](material.md#固定版本复验a109b20a)

### [纯深度与 Mesh 消费者复验](material.md#纯深度与-mesh-消费者复验)

### [原始 Mesh 多组绘制](material.md#原始-mesh-多组绘制)

### [四组材质与实例分批](material.md#四组材质与实例分批)

### [复现](material.md#复现)

## [交接初查、设备与无窗口绘制](device.md)

### [Gneiss 交付核对](device.md#gneiss-交付核对)

### [窗口输出复验](device.md#窗口输出复验)

### [初次审计复验范围](device.md#初次审计复验范围)

### [当前入口](device.md#当前入口)

### [023–025 M1 验收](device.md#023025-m1-验收)

### [021–022 关闭和丢失](device.md#021022-关闭和丢失)

### [017–020 提交观察与退休](device.md#017020-提交观察与退休)

### [早期设计推演](device.md#早期设计推演)

### [013–016 无窗口设备与默认队列](device.md#013016-无窗口设备与默认队列)

### [启动与退出的顺序推演](device.md#启动与退出的顺序推演)

### [从调用方复核已完成项](device.md#从调用方复核已完成项)

### [010–012 设备身份与资源保活验证](device.md#010012-设备身份与资源保活验证)

### [007 诊断验证](device.md#007-诊断验证)

### [006 故障注入验证](device.md#006-故障注入验证)

### [005 模拟队列验证](device.md#005-模拟队列验证)

### [004 提交契约验证](device.md#004-提交契约验证)

### [003 运行库消费验证](device.md#003-运行库消费验证)

### [002 构建验证范围](device.md#002-构建验证范围)

### [M2 无窗口绘制和计算 · GCR/GRO/GSR/GSH/GBP/GMT](device.md#m2-无窗口绘制和计算--gcrgrogsrgshgbpgmt)

### [048 无窗口验收](device.md#048-无窗口验收)

## [呈现、传输与渲染图](gpu-graph.md)

### [M3 帧与呈现 · GFP/GWP](gpu-graph.md#m3-帧与呈现--gfpgwp)

### [063 跨平台呈现与关闭](gpu-graph.md#063-跨平台呈现与关闭)

### [M4 传输、着色器和管线服务 · GMT/GBP/GSH/GSL/GDT](gpu-graph.md#m4-传输着色器和管线服务--gmtgbpgshgslgdt)

### [094 便携路径复验](gpu-graph.md#094-便携路径复验)

### [M5 渲染图 · GRG](gpu-graph.md#m5-渲染图--grg)

### [115 与 118 图诊断复验](gpu-graph.md#115-与-118-图诊断复验)

## [场景、标准效果与独立消费者](rendering.md)

### [M6 材质、几何与保留场景 · GSC/GMS/GRP](rendering.md#m6-材质几何与保留场景--gscgmsgrp)

### [M7 标准渲染与示例 · GRP/GMS/GSC](rendering.md#m7-标准渲染与示例--grpgmsgsc)

### [174 标准效果与窗口组合](rendering.md#174-标准效果与窗口组合)

### [查看器 WebGPU 通知与轮询实验](rendering.md#查看器-webgpu-通知与轮询实验)

### [M8 独立消费者 · GSI/GSC/GRP](rendering.md#m8-独立消费者--gsigscgrp)

## [诊断、回归与基准](diagnostics.md)

### [M9 诊断、分发与最终验收 · GDT/GAC](diagnostics.md#m9-诊断分发与最终验收--gdtgac)

### [203 无日志故障报告](diagnostics.md#203-无日志故障报告)

### [204 命令调试标记](diagnostics.md#204-命令调试标记)

### [205 整幅图像回归](diagnostics.md#205-整幅图像回归)

### [206 离屏压力与满载关闭](diagnostics.md#206-离屏压力与满载关闭)

### [207–210 原生模块基准](diagnostics.md#207210-原生模块基准)

## [安装、退役与交接预审](delivery.md)

### [M9 交付与分发](delivery.md#m9-交付与分发)

### [211–213 安装与部署](delivery.md#211213-安装与部署)

### [213 Web 布局包查找](delivery.md#213-web-布局包查找)

### [213 候选 SDK 逐文件复核](delivery.md#213-候选-sdk-逐文件复核)

### [213 源码包父工程试验](delivery.md#213-源码包父工程试验)

### [213 源码发布流程本地复验](delivery.md#213-源码发布流程本地复验)

### [214 旧版隔离核对](delivery.md#214-旧版隔离核对)

### [独立构建与归档快照](delivery.md#独立构建与归档快照)

### [退役结果](delivery.md#退役结果)

### [215 独立示例](delivery.md#215-独立示例)

### [Linux 桌面复验](delivery.md#linux-桌面复验)

### [旧版退役后的完整原生矩阵](delivery.md#旧版退役后的完整原生矩阵)

### [216 交接预审](delivery.md#216-交接预审)

### [Caors 0.17.0 与可选 CPU 分析](delivery.md#caors-0170-与可选-cpu-分析)

### [候选流程本地演练](delivery.md#候选流程本地演练)

### [Windows 联合 SDK](delivery.md#windows-联合-sdk)
