<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit 实施计划

[路线图](../roadmap.md) · [验收记录](../records/acceptance.md) · [目标契约](../design/README.md)

## Tracy 专题 v0.1.2

[调用方契约](../design/diagnostics-testing.md#gpu-性能分析专题-v012)以 v0.75.0 为起点。
GT01–06 依次覆盖 Caors CPU 部署、204 调试区间、092 双端时间戳、093 采集交付、
物理通道与图关联、V1–V10 和曲线基准。GT07-A 必须实测，GT07-B 待探针通过且另获批准。
GT-RD 按外部捕获环境核验。[专题验收](../records/gpu-profiling.md)列出缺口。下表的可选分类保留原始路线图口径。

## Gneiss 交付缺口核对

核对基线为 Granit `dc895c0e`、Gneiss `d4cb62f0` 与 v0.269 的 F03、GIP。
下表按相同证据合并连续编号，每项只计一次。按初次审计时的阶段划分，174 项必需任务中，43 项在已通过的
M0–M2 范围内，108 项属于正在收口的 M3–M7，23 项属于 M8–M9。
阶段通过只覆盖当时声明的范围。后两组已有实现和测试，不能将 131 项视为待开发量。
四项可选能力另列。正式交接以 216 固定可消费版本为准，不等待 Gneiss 实现。

| 编号 | 核对结果 | 证据与剩余检查 |
|---|---|---|
| 000–007 | 已验证 | 基线、处置、构建和可控后端见当前入口。跨平台分发归 211–213。 |
| 010–025 | 已验证 | 025 覆盖双后端设备生命周期。故障注入与真实设备丢失需分开报告。 |
| 030–048 | 已验证 | 048 覆盖无窗口绘制、计算、回读及失败路径。 |
| 050–056、061–062 | 已实现，有实机证据 | [窗口消费者](../../tests/packaging/gpu/lifecycle.cpp)覆盖桌面双窗口，浏览器另有双 Canvas 记录。[Linux Wayland 和 XCB](../records/acceptance.md#linux-桌面复验)双窗通过软件驱动验证。 |
| 057–059、063 | 已验证 | [跨平台呈现与关闭](../records/acceptance.md#063-跨平台呈现与关闭)覆盖 Windows 基础路径、Linux 软件驱动 EXT、浏览器末帧延迟及帧槽复用。设备丢失为注入。 |
| 070–078 | 已实现 | 对照分配预算与实际占用，复验在途上传、回读取消和乱序回收。 |
| 079–085 | 已实现 | 汇总布局复用、动态偏移、单次创建、无缓存及预热失败路径。 |
| 086–090 | 已实现 | [同源 HLSL 检查](../../tests/shader_tools/portable.py)与运行时消费者已有覆盖。双目标结果见 [094 复验](../records/acceptance.md#094-便携路径复验)。 |
| 094 | 已验证便携路径 | Windows Vulkan 与浏览器 WebGPU 分别验证实际分配、传输、布局和同源输出。范围见 M4。 |
| 100–110 | 已实现 | [图编译测试](../../tests/render_graph/compile_test.cpp)覆盖依赖、裁剪和寿命。 |
| 111–117 | 已实现 | [图消费者](../../tests/packaging/gpu/graph_case.h)和 M7 绘制已有覆盖。按真实附件与绑定复核计划重用、拒绝和池化。 |
| 118 | 已验证 | 串行单队列图覆盖双后端执行、重绑与回读，模拟接纳不明及分批退休。 |
| 120–135 | 已实现 | [材质与场景消费者](../../tests/packaging/gpu/material_case.h)覆盖替换、旧版本和快照保活。 |
| 136–147 | 已实现 | 远近视图、分批、Feature、历史和需求反馈已有分项测试。Windows 双窗口组合见[窗口输出复验](../records/acceptance.md#窗口输出复验)。 |
| 148 | 已验证 | 双后端核对旧快照与材质像素，场景测试覆盖两种视图关闭顺序。 |
| 150–162 | 已实现 | [标准绘制消费者](../../tests/packaging/gpu/unlit_case.h)与 M7 各节记录覆盖光照、阴影、环境及透明。 |
| 163–172 | 已实现 | 汇总后处理、Canvas、文字、调试绘制、拾取、ImGui 与 Forward 的输出及失败测试。 |
| 173–174 | 单采样基线已验证 | [标准效果与窗口组合](../records/acceptance.md#174-标准效果与窗口组合)已复验 Windows 和 Linux Wayland 双窗、ImGui 和 Forward。已核对异格式等待、可选绘制跳过、必需输出失败与重试。 |
| 180 | 已验证 | Windows 共享与 Web 静态安装消费者覆盖启动、绘制、失败和退出。 |
| 181 | 已验证 | 独立宿主从 SDK 编译 HLSL，同一份双目标制品由两端安装消费者使用。 |
| 182–183 | 已验证 | 两端安装消费者覆盖场景更新后旧快照保活、自定义特性的组合与缺失输入。 |
| 184 | 已验证 | 双后端核对缺级拒绝与补齐、离散 LOD、单来源撤销和新旧分配峰值。 |
| 185 | 已验证 | 180–184 覆盖公开接口与安装消费，隔离部署另验 213。 |
| 200–201 | 已验证 | 从资源、命令和已接纳提交查询有界保活路径，覆盖身份失效和诊断副本寿命。 |
| 202–203 | 部分验证 | 分层结果见 M9。真实驱动丢失未复现，故障注入单独记录。 |
| 204 | 必需标记已验证 | Vulkan 与 WebGPU 均已验证[命令标记](../records/acceptance.md#204-命令调试标记)。外部捕获可选。 |
| 205 | 离屏基线已验证 | [五组整图回归](../records/acceptance.md#205-整幅图像回归)覆盖 Windows Vulkan 和 Chrome WebGPU，Linux 软件驱动另有复验。 |
| 206 | 离屏基线已验证 | [离屏压力测试](../records/acceptance.md#206-离屏压力与满载关闭)覆盖队列满载、重试、回读和退出排空。长测限 Windows Vulkan。 |
| 207–210 | Windows 原生基准已验证 | [图编译执行、材质准备与发布、场景更新与快照、传输延迟和预算](../records/acceptance.md#207210-原生模块基准)。尚无跨平台性能结论。 |
| 211–213 | 部分验证 | [安装与部署](../records/acceptance.md#211213-安装与部署)覆盖 Windows 静态与共享、浏览器 WebGPU，Windows 共享另做完整隔离。[Linux 双编译器](../records/acceptance.md#linux-桌面复验)静态与共享均通过。仍需 202 前置与发行候选复验。 |
| 214 | 已退役 | [旧版隔离核对](../records/acceptance.md#214-旧版隔离核对)已验证归档恢复。当前源码移除旧版目录，旧 SDK 停止常规发布。 |
| 215 | 已验证 | [独立示例](../records/acceptance.md#215-独立示例)已用 Windows 和 [Linux 共享 SDK](../records/acceptance.md#linux-桌面复验) 重建。见[公共目标与示例](../reference/modules.md)。 |
| 216 | 未达到交接条件 | [Windows 联合 SDK 预审](../records/acceptance.md#216-交接预审)已核对源码摘要与文件清单。仍需完整矩阵和正式候选制品。 |
| 060 | 可选，部分验证 | SDL3 适配器已有 Win32 消费证据，不要求 GPU Core 链接 SDL3。 |
| 091 | 可选，未找到完整公共实现 | 内部资源槽不等同于公开资源表。 |
| 092–093 | 专题内必需 | 已有[通道计时与采集](../guides/gpu-profiling.md)，专题单独验收。 |

### 优先核对的使用路径

1. Windows 已验证[图输出到交换链](../design/rendering/render-graph.md#输出到交换链)。
   [Viewer 双窗测试](../guides/model-viewer.md#新架构桌面示例)按 GSC26–27、GWP20/41 共享
   Snapshot 和 Device，验证不同尺寸的 View 分别提交、暂停、恢复与独立关闭。
   原离屏测试仍负责像素比较。待复验其他目标平台及延迟退休时的资源占用。
2. 继续分列可控故障、软件驱动与硬件证据。有支持增强路径的硬件时复验 057 的呈现 Fence。
3. 按已验证的 094、118、148、174 和 185 继续核对交付矩阵。Gneiss 的 World 同步、资产调度和
   实际接入仍由消费方负责。联调时核对双方 Caors 版本与摘要，重编宿主与插件并核验
   最终进程运行库身份。

## 如何读表

- 任务编号稳定，末两列省略 GRANIT-。同一行各项都需要满足，编号顺序不表示执行顺序。
- 技术输入只要求用到的契约可用。验收前置要求对应证据。025、048、063、094、118、
  148、174、185、202、216 汇总证据，引用这些节点也按验收处理。此分类供排程复核，
  不生成链接依赖。每项仍需独立记录实际验证，不能靠前置通过自动关闭。
- 216 的必需范围含自身及已完成前置共 174 项。060、091、092、093 独立可选。启用后补充对应证据，
  093 的时间戳路径须验证 092。084 的无缓存路径和 204 的 Marker 属于必需范围。
- 每批开始时核对任务的领域契约、非目标、调用方和测试。默认不包含其他阶段能力、
  未授权跨仓库改动、删除或发布。完成后把结论和证据链接留在对应 PR 或版本页，
  从这里移出已完成项，把仍被引用的编号指向其证据，避免留下断开的依赖。
- 旧线的同名能力不能直接关闭新任务。实施与验收分开，缺测保留原因、影响和恢复条件。

### 公共能力的验收要求

按[公共 API 使用与验收](../design/public-api.md)逐项区分设计、内部实现、公共功能和集成证据。
面向用户的任务在编码前写调用样例，交付时附仅依赖公共接口的独立消费者及成功、失败观察结果。
只有内部测试时保留公共部分待验。纯内部任务记录下游验证位置，无需增加公开接口。
这一要求适用于后续各阶段。首个调用场景随对应能力实施，180–185 汇总独立应用，215 整理正式示例。

013–016 的消费者按阶段扩展。先从无窗口入口验证启动、主动取消与直接退出，
保留实例直到必要回调完成。取消排序与最后推进者按[设备草案](../design/gpu/device-api.md)评审，
具体试验见[验收矩阵](../design/diagnostics-testing.md)。013–015 先证明初始化清理，设备完整排空在 021–025 回验。
025 汇总两端运行和关闭证据。030–031 先验证创建与借用，
依赖后续录制、提交和回读的检查放在 039–048，保留对应回验项。技术输入可在回验前供下游使用，
避免等待后续任务才开始开发。

### 本轮核对的依据

- 根构建已接入 CaorsBuild 和 Caors。002 检查构建隔离，003 验证实际运行库消费。
- 046 和 047 需要可用的命令、管线和传输契约，同时要有 025 的双后端生命周期证据。
  技术输入可提前联调，不能据此跳过验收。180 使用 048 的真实绘制与计算结果。
- 202 组合各阶段证据，211 另做平台运行。213 需要可用的安装配置和 185 的消费结果。
  214 的退役和 215 的示例分别验收，最终都由 216 复核。
- 未增加候选表之外的前置。接纳不明和无帧推进见[生命周期验收](../design/diagnostics-testing.md)。
  最低设备能力或产品范围若需改变，保留阻塞并另行决策。

### 避免循环等待

- 002 使用已交接的 CaorsBuild 建立构建入口。003 用真实消费者核对解析 Pin。002 不等待 003 的运行库接入结果，二者都不能绕过上游交接。
- 010–012 用可控身份和记录测所有权。019 先交付进度契约供 020–024 接入，真实证据由 023/024 回填到 019，025 检查两端。M1 用最小后端工作验证完成，无需等 M2 公共录制 API。Mock 成功不能关闭真实设备验收。
- 042 先定义访问，043 汇总队列状态。046/047 用显式布局和固定目标样例，上传回读走 044/045。088 的双目标可行性探测可提前，编译器不链接 Device。086 可用固定反射样本，090 再对照真实编译产物。
- 110 生成逻辑计划，112 落实物理分配，111 执行绑定，114 统一提交。115–117 不反向限制第一份计划。135 不等待每个视图，147 不等待 184 返回本帧资源。
- 180–184 消费公开接口，185 汇总。213 用待验收的本地安装产物，216 再决定能否交接。不得先要求正式发布、真实 Gneiss 集成或下一项目的测试通过。

### 独立构建与交接演练

| 任务 | 操作与通过依据 |
|---|---|
| 002/003 | 从清洁目录分别作为独立工程、父工程子项目构建。仅消费 Core，检查不传播 SDL3、Jobs 或宿主编译器。预置固定依赖后断网复建，缺依赖时明确失败。现行入口见[构建指南](../guides/build.md)，新目标按实际配置核对。 |
| 211/212 | Native Vulkan 在支持的静态与共享配置分别完成最终链接和运行。Web 用 Emscripten 静态目标在浏览器验证 WebGPU 与单线程推进。核对禁用或错误后端组合的诊断。宿主工具与目标产物分开。 |
| 213 | 安装到 A，将前缀迁到 B，在看不到原源码、构建树及 A 的环境中仅用导出目标编译独立消费者。运行时仅保留运行闭包，核对动态依赖及 Web 部署文件。移动后仍引用 A 即失败。 |
| 214/215 | 核对旧入口隔离、退役清单及授权，使用实际交付头和目标重建示例。删除材料、提交或发布不属于验收动作。 |
| 216 | 按 PKG01–12 核对版本、提交、工具链、ABI、依赖摘要、实际许可证与 NOTICE、逐文件 SHA256 和外置归档摘要。缺必需证据或有失败时列出阻塞，不签发通过结论。 |

## M3 帧与呈现 · GFP/GWP

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-050 | Surface Source | 验证宿主来源类型、有效期和失效处理，借用窗口不得被 Granit 销毁。 | 004 | — |
| GRANIT-051 | Instance Surface | 验证 Instance 与 Surface 来源兼容性，创建失败不损坏宿主，依赖解除前不提前释放。 | 050, 013 | — |
| GRANIT-052 | Adapter Support | 针对目标 Surface 查询呈现能力，拒绝不兼容适配器，同时保留合法离屏路径。 | 051, 014 | — |
| GRANIT-053 | Swapchain | 按 Surface 能力选择格式、尺寸与模式。零尺寸暂停或按契约跳过，重建失败不得错误复用旧图像。 | 052, 015 | — |
| GRANIT-054 | Acquisition Lease | GFP07–13/18–19：Move-only Acquisition Lease，验证身份，Present/Cancel 后拒绝非法使用。 | 053 | — |
| GRANIT-055 | Submit Present | GFP14–17：分别记录提交结果、呈现入队与取得资格消费。呈现失败不重提已接纳命令。 | 054, 043 | — |
| GRANIT-056 | Generation | GFP21–25：Generation 重建、旧代停止接纳、按 Backend 能力共存，不隐藏全 Device 等待。 | 053 | — |
| GRANIT-057 | Presentation Retirement | GFP14/22：分别验收[基础与增强路径](../design/gpu/frame-presentation.md#vulkan)的提交前后取消、连续重建、目标丢失及末次呈现后直接关闭。验证 GPU 使用结束，增强路径检查呈现 Fence，基础路径检查等待范围、失败处理与无后继帧排空。 | 055, 056, 020 | — |
| GRANIT-058 | Frame Context | 让多个 View 共享临时资源并延迟一个提交，验证 Frame Context 仅在全部相关使用安全后复用，独立于图像索引。 | 020 | — |
| GRANIT-059 | Frame Lease | GFP26–33：Frame Lease/Slot incarnation，未提交命令及 CPU 借用阻止复用，容量独立。 | 058, 040 | — |
| GRANIT-060 | 可选 SDL3 Surface Adapter（不拥有 Window） | 分别构建启用与关闭 SDL3 适配的配置。验证借用窗口、失败解除和多窗口隔离，Core 不传播 SDL3 依赖。 | 051 | — |
| GRANIT-061 | Web Canvas | 在浏览器验证 Canvas 绑定、重配、纹理过期及恢复，末帧后保留事件推进，单目标失败不阻塞事件循环。 | 057, 024 | — |
| GRANIT-062 | 外部宿主多窗口 Presentation 生命周期 | GFP06/20：独立宿主双窗口共享 Device，单窗口不可呈现时另一窗口继续工作。注入清理延迟，验证宿主有界推进、[共享队列暂忙](../design/gpu/presentation-api.md#共享队列暂忙)后恢复且不重放。 | 057, 059, 046 | — |
| GRANIT-063 | M3 验收 | GFP/GWP 综合验收：独立宿主、无 Window Core、Web 非阻塞、多窗口及分路径退休。 | — | 061, 062, 025 |

## M4 传输、着色器和管线服务 · GMT/GBP/GSH/GSL/GDT

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-070 | Memory Intent | 对照上传、回读与设备常驻意图验证实际内存能力，不支持直接映射时检查合法替代路径或明确失败。 | 030, 031 | — |
| GRANIT-071 | Allocation Budget | GMT06–09：实际 Backing 预算、逻辑/估算/实际统计、未知不填零，Slice 复用不归还 Backing 预算。 | 070 | — |
| GRANIT-072 | Staging Pool | GMT10–13：Page Pool、独立大块、在途保活及实际释放才归还预算。 | 071, 020 | — |
| GRANIT-073 | Upload Batch | GMT14–24：统一 Queue Ordering、源消耗/完成/成功分离、字节与操作数限制。 | 072, 044 | — |
| GRANIT-074 | Texture Layout | GMT27–29：Region 与 Layout 分离，格式、范围、对齐、溢出及 Backend 转换。 | 031 | — |
| GRANIT-075 | Mapping Lease | GMT30：拥有型 Mapping Lease，验证访问与释放条件。 | 030, 019 | — |
| GRANIT-076 | Async Readback | GMT30–36：真实 GPU 完成、映射、拥有型 CPU 交付及取消后的安全清理。 | 075, 045 | — |
| GRANIT-077 | Backpressure | GMT23–26：有界接纳、保留普通提交及退休路径。异步容量等待为可选集成。 | 073, 076 | — |
| GRANIT-078 | Mip Upload | 上传多个 mip 和边缘区域并回读核对，覆盖越界层级、行距和压缩块限制，未写区域按有效性契约处理。 | 073, 074 | — |
| GRANIT-079 | Binding Key | 对等价布局验证规范化键。改变影响兼容性的字段后不得误命中，哈希冲突时核对完整描述。 | 034, 036 | — |
| GRANIT-080 | Layout Interning | GBP03–07：规范化 Key、碰撞验证、Device-local Interning、独立 Owner。 | 079 | — |
| GRANIT-081 | Dynamic Offset | GBP10–16：实际 Device Limits、Dynamic Offset 与 Portable Uniform Lowering。可选优化不强制。 | 035, 036 | — |
| GRANIT-082 | Pipeline Service | 验证按设备创建与复用，编译失败可观察且不发布无效对象，关闭期间已接纳工作有终态。 | 037, 038 | — |
| GRANIT-083 | Single-flight | 并发请求同一兼容键只启动一次创建。取消一个观察者不影响其他需求，失败后按策略允许重试。 | 082 | — |
| GRANIT-084 | Driver Cache | GBP30–32：区分三类 Cache，验证 Driver Cache 兼容性，无效缓存可重建。仅对提供该能力的后端验证驱动缓存，缺失该能力时验证普通创建路径。 | 082 | — |
| GRANIT-085 | Warmup | 分开验证驱动预热与驻留预热，容量受限时逐项报告，普通创建与预热共享设施且不重复创建。 | 083 | — |
| GRANIT-086 | Reflection | GSH11–15：独立不可变 Reflection、Entry/Binding/Layout，不替代 Access Tracking。 | 004 | — |
| GRANIT-087 | Shader Library | 无 Device 加载 CPU Library，验证多设备 Module Cache 隔离，更新失败不替换可用版本。 | 086, 033 | — |
| GRANIT-088 | Compiler | GSH01–08/GSL：按[HLSL 编译基线](../design/rendering/shader.md#语言与编译)实现独立于 Device 的宿主编译器，注入 Include Resolver，验证实际目标格式。 | 003 | — |
| GRANIT-089 | Definition IR | 从 Definition IR 验证 pass、property、variant 与 state 的关联。错误引用给出可定位诊断，避免依赖特定文件语法。 | 003 | — |
| GRANIT-090 | Portable Profile | 用同一份 HLSL 源码在声明的 Native 与 Web 目标编译并核对反射和布局。越过 portable 限制应诊断，未运行目标单列。对照 Native Vulkan 的 SPIR-V 与浏览器 WebGPU 的 WGSL 实际输出。 | 086, 088, 089 | — |
| GRANIT-091 | Resource Table | GBP18–29：可选 Resource Table，版本保活、容量、Slot Generation 与保守访问。不阻塞 Explicit Binding。 | 035, 020 | — |
| GRANIT-092 | Timestamp | 可选。验证时间戳支持探测、可用性和时钟域。不可用时继续渲染，不以 CPU 时间填补 GPU 结果。 | 039, 019 | — |
| GRANIT-093 | Profiler | 可选。延迟查询结果并关闭分析，验证异步交付和安全回收，不强制普通帧等待。缺失样本明确标识。 | 092, 076 | — |
| GRANIT-094 | M4 验收 | GMT/GBP/GSH/GSL 综合验收：有界 Transfer、实际 Backing、回读、布局与编译。可选091–093不阻塞 portable。 | — | 077, 078, 080, 081, 084, 085, 087, 090 |

## M5 渲染图 · GRG

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-100 | Definition | GRG：定义与执行分离，非法定义拒绝。 | 004 | — |
| GRANIT-101 | Resource Version | GRG：逻辑版本与物理资源分离，验证读写版本。 | 100 | — |
| GRANIT-102 | Imported Slot | GRG：导入槽位绑定兼容性及实际寿命。重绑时检查导入资源别名是否使依赖假设失效。 | 101 | — |
| GRANIT-103 | Transient | GRG：临时资源声明及初始化有效性。 | 101 | — |
| GRANIT-104 | Typed Pass | GRG：类型化 Pass 数据与录制回调寿命。 | 100 | — |
| GRANIT-105 | Access | GRG：访问范围与声明一致，拒绝非法访问。 | 101, 104, 042 | — |
| GRANIT-106 | Dependency | GRG：依赖边及循环检测。 | 105 | — |
| GRANIT-107 | Culling | GRG：输出及显式副作用决定裁剪根。 | 106 | — |
| GRANIT-108 | Scheduling | GRG：稳定合法排序及依赖保持。 | 107 | — |
| GRANIT-109 | Lifetime | GRG：资源生命周期覆盖全部实际使用。 | 108 | — |
| GRANIT-110 | Compiled Plan | GRG：不可变计划及兼容性验证。 | 102, 103, 109 | — |
| GRANIT-111 | Execution | GRG：执行绑定与失败清理。 | 110, 112 | — |
| GRANIT-112 | Allocation | GRG：临时分配预算及失败回滚。 | 110, 071 | — |
| GRANIT-113 | RHI Access | GRG：统一 RHI Access Tracking，不建立第二套 Barrier 权威。按实际队列顺序衔接录制摘要，逻辑版本不代替物理同步。 | 105, 043 | — |
| GRANIT-114 | Recording Submission | GRG：统一提交，已接纳工作不回滚。 | 111, 113, 041 | — |
| GRANIT-115 | Inspector | GRG：检查图依赖、裁剪及资源寿命。 | 110 | — |
| GRANIT-116 | Plan Reuse | GRG：复用前验证拓扑及绑定兼容。 | 114 | — |
| GRANIT-117 | Pooling | GRG：安全池化，复用不等于实际释放。 | 112, 020 | — |
| GRANIT-118 | M5 验收 | GRG：综合验收图依赖、真实执行及失败路径。 | — | 114, 115, 116, 117 |

## M6 材质、几何与保留场景 · GSC/GMS/GRP

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-120 | Geometry | GSC/GMS/GRP/GSI：几何布局及范围验证。 | 030 | — |
| GRANIT-121 | Mesh Primitive | GSC/GMS/GRP/GSI：Primitive 索引与材质绑定合法性。 | 120 | — |
| GRANIT-122 | Retention | GSC/GMS/GRP/GSI：实际资源保活至最后使用。 | 121, 018 | — |
| GRANIT-123 | Material Definition | GSC/GMS/GRP/GSI：不可变材质定义及兼容性。 | 089 | — |
| GRANIT-124 | Schema | GSC/GMS/GRP/GSI：参数 Schema 与类型验证。 | 123, 086 | — |
| GRANIT-125 | Instance | GSC/GMS/GRP/GSI：实例参数更新及非法值拒绝。 | 124 | — |
| GRANIT-126 | Packing | GSC/GMS/GRP/GSI：布局、对齐及参数打包。 | 124 | — |
| GRANIT-127 | Preparation | GSC/GMS/GRP/GSI：候选 Binding 准备失败保留旧状态。 | 125, 126, 035 | — |
| GRANIT-128 | Publication | GSC/GMS/GRP/GSI：发布新 Binding，旧版本安全退休。乱序完成只允许仍匹配的候选发布，旧命令实际参数不可覆盖。 | 127, 020 | — |
| GRANIT-129 | Migration | GSC/GMS/GRP/GSI：定义演进及不兼容参数处理。 | 128 | — |
| GRANIT-130 | Pipeline Resolution | GSC/GMS/GRP/GSI：Pipeline 解析与兼容性验证。按完整绘制条件合并请求，等待者撤回及晚到结果独立验收。 | 123, 083, 087 | — |
| GRANIT-131 | Object Identity | GSC/GMS/GRP/GSI：Scene 归属、对象身份及 Generation。 | 004 | — |
| GRANIT-132 | Retained Scene | GSC/GMS/GRP/GSI：Retained Scene 权威状态及资源依赖。 | 131 | — |
| GRANIT-133 | Update Batch | GSC/GMS/GRP/GSI：增量失败强保证或标记基线失效（GSC21）。已应用后快照槽满不得重放。半应用失效必须恢复基线。 | 132 | — |
| GRANIT-134 | Replacement | GSC/GMS/GRP/GSI：Full Sync 恢复，拒绝旧 Epoch。 | 133 | — |
| GRANIT-135 | Snapshot | GSC/GMS/GRP/GSI：固定 Revision、旧 Snapshot 保活及有界容量。记录多 View 共享字节、峰值和慢读者保活。 | 134 | — |
| GRANIT-136 | View Family | GSC/GMS/GRP/GSI：多 View 独立状态及寿命。 | 135 | — |
| GRANIT-137 | Visibility | GSC/GMS/GRP/GSI：可见性与保守裁剪。 | 136 | — |
| GRANIT-138 | LOD | GSC/GMS/GRP/GSI：LOD 选择与可用资源约束。 | 137, 121 | — |
| GRANIT-139 | Draw Packet | GSC/GMS/GRP/GSI：Draw Packet 拥有实际依赖。 | 138, 122, 128, 130 | — |
| GRANIT-140 | Sorting Batching | GSC/GMS/GRP/GSI：排序与批处理保持渲染语义。 | 139 | — |
| GRANIT-141 | Instancing | GSC/GMS/GRP/GSI：实例化布局及容量验证。 | 140 | — |
| GRANIT-142 | Pipeline Definition | GSC/GMS/GRP/GSI：Pipeline 定义与执行状态分离。 | 100 | — |
| GRANIT-143 | Pipeline Instance | GSC/GMS/GRP/GSI：实例状态及独立 View 使用。 | 142, 110 | — |
| GRANIT-144 | Feature | GSC/GMS/GRP/GSI：Feature 组合、依赖及失败处理。分别验证可选绘制跳过、必需输出缺失及受影响范围。 | 143, 145 | — |
| GRANIT-145 | Blackboard | GSC/GMS/GRP/GSI：Blackboard 类型与作用域验证。 | 142 | — |
| GRANIT-146 | History | GSC/GMS/GRP/GSI：History 失效及安全退休。跳帧不推进历史，恢复时校验连续性和兼容性。 | 143, 020 | — |
| GRANIT-147 | Demand Feedback | GSC/GMS/GRP/GSI：拥有型需求反馈及 Revision 验证。区分完整空集合、局部变化、未反馈和 View 关闭。 | 138 | — |
| GRANIT-148 | M6 验收 | GSC/GMS/GRP/GSI：综合验收旧快照隔离、材质发布及多 View。 | — | 118, 129, 141, 144, 146, 147 |

## M7 标准渲染与示例 · GRP/GMS/GSC

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-150 | Standard Material | 标准渲染领域契约：标准材质参数与布局。 | 128, 090 | — |
| GRANIT-151 | Unlit | 标准渲染领域契约：Unlit 输出及独立组合。 | 139, 144, 114 | — |
| GRANIT-152 | Forward Opaque | 标准渲染领域契约：Opaque 深度与颜色输出。 | 139, 144, 114 | — |
| GRANIT-153 | PBR | 标准渲染领域契约：PBR 光照及材质响应。 | 150, 152, 155 | — |
| GRANIT-154 | Light Packing | 标准渲染领域契约：光源单位、颜色及打包。 | 126 | — |
| GRANIT-155 | Directional | 标准渲染领域契约：Directional 光照方向及强度。 | 154 | — |
| GRANIT-156 | Point Spot | 标准渲染领域契约：Point/Spot 范围与衰减。 | 154 | — |
| GRANIT-157 | Shadow | 标准渲染领域契约：Shadow Feature 与缓存失效。 | 155, 152 | — |
| GRANIT-158 | Filtering | 标准渲染领域契约：阴影过滤及边界。 | 157 | — |
| GRANIT-159 | Environment | 标准渲染领域契约：环境资源与颜色空间。 | 128 | — |
| GRANIT-160 | IBL | 标准渲染领域契约：IBL 离线产物及运行时消费。 | 159, 150 | — |
| GRANIT-161 | Sky | 标准渲染领域契约：Sky 与环境一致性。 | 159, 144 | — |
| GRANIT-162 | Transparent | 标准渲染领域契约：透明排序及混合。 | 152, 140 | — |
| GRANIT-163 | HDR | 标准渲染领域契约：Linear HDR 工作流程。 | 152 | — |
| GRANIT-164 | Exposure | 标准渲染领域契约：曝光独立配置及响应。 | 163 | — |
| GRANIT-165 | Tone Mapping | 标准渲染领域契约：Tone Mapping 与曝光分离。 | 164 | — |
| GRANIT-166 | FXAA | 标准渲染领域契约：FXAA 作为可组合 Feature。 | 165 | — |
| GRANIT-167 | Canvas | 标准渲染领域契约：Canvas 独立于 PBR Scene。 | 144, 114 | — |
| GRANIT-168 | Text | 标准渲染领域契约：文本布局与实际绘制，不扩展为 UI 框架。 | 167 | — |
| GRANIT-169 | Debug Draw | 标准渲染领域契约：Debug Draw 生命周期及容量。 | 144, 114 | — |
| GRANIT-170 | Picking | 标准渲染领域契约：Picking 身份及回读结果验证。 | 144, 076, 114 | — |
| GRANIT-171 | ImGui | 标准渲染领域契约：ImGui Renderer 不拥有 Platform。 | 144, 114 | — |
| GRANIT-172 | Forward Pipeline | 标准渲染领域契约：Forward Feature 组合及实际输出。 | 153, 156, 158, 160, 161, 162, 165 | — |
| GRANIT-173 | Model Viewer | 标准渲染领域契约：Model Viewer 综合示例，不替代领域验收。 | 172 | 063 |
| GRANIT-174 | M7 验收 | 标准渲染领域契约：标准渲染各必需 Feature 的实际输出及失败验收。 | — | 148, 151, 166, 168, 169, 170, 171, 173 |

## M8 独立消费者 · GSI/GSC/GRP

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-180 | GPU Consumer | GSI/GSC/GRP：独立公共 GPU API 消费者及真实 Backend。复用前序消费者，验证从装包到退出的完整使用流程。 | — | 048 |
| GRANIT-181 | Asset Builder Consumer | GSI/GSC/GRP：独立资源构建消费者，不依赖 Gneiss Cooker。 | 090, 087 | — |
| GRANIT-182 | Scene Consumer | GSI/GSC/GRP：独立 Scene/Snapshot 消费者及旧版本保活。 | 135, 122, 128 | — |
| GRANIT-183 | Feature Consumer | GSI/GSC/GRP：自定义 Feature 消费者及组合验证。 | 144, 114 | — |
| GRANIT-184 | Streaming Consumer | GSI/GSC/GRP：独立需求反馈、Mip/LOD 与驻留消费者。覆盖乱序 mip、离散 LOD、撤销单一来源及新旧分配峰值。 | 147, 078, 077, 122 | — |
| GRANIT-185 | Integration Review | GSI/GSC/GRP：综合独立消费者验收。真实 Gneiss 集成归 Gneiss 阶段。 | — | 180, 181, 182, 183, 184 |

## M9 诊断、分发与最终验收 · GDT/GAC

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-200 | Resource Inspector | TST/CI/BM/PKG/AFR：有界资源检查及身份验证。 | 011, 007 | — |
| GRANIT-201 | Retention Diagnostics | TST/CI/BM/PKG/AFR：实际保活关系与诊断寿命。 | 018, 020, 007 | — |
| GRANIT-202 | Validation Matrix | TST/CI/BM/PKG/AFR：CPU/Mock/真实 Backend 分层验收。 | — | 025, 048, 063, 094, 118, 148, 174, 185 |
| GRANIT-203 | Fault Report | TST/CI/BM/PKG/AFR：故障注入、Device Lost 及实际失败事实。 | 006, 022 | — |
| GRANIT-204 | Capture | TST/CI/BM/PKG/AFR：Debug Marker 与可选 Capture。 | 039, 007 | — |
| GRANIT-205 | Image Regression | TST/CI/BM/PKG/AFR：实际图像输出及明确容差。 | 045 | 174 |
| GRANIT-206 | Stress | TST/CI/BM/PKG/AFR：长期压力、容量及资源释放。 | — | 185, 174 |
| GRANIT-207 | Graph Benchmark | TST/CI/BM/PKG/AFR：Graph 编译及执行基准。 | — | 118 |
| GRANIT-208 | Material Benchmark | TST/CI/BM/PKG/AFR：Material 准备及发布基准。 | 129, 130 | — |
| GRANIT-209 | Scene Benchmark | TST/CI/BM/PKG/AFR：Scene 更新及 Snapshot 基准。 | — | 148 |
| GRANIT-210 | Transfer Benchmark | TST/CI/BM/PKG/AFR：Transfer 吞吐、延迟及预算基准。 | — | 094 |
| GRANIT-211 | Native Web | TST/CI/BM/PKG/AFR：Native/Web 实际平台运行，区分未运行与通过。Native 仅 Vulkan，Web 仅 Emscripten 浏览器 WebGPU。 | — | 202 |
| GRANIT-212 | Static Shared | TST/CI/BM/PKG/AFR：Static/Shared 及 ABI 消费者验证。 | 003 | — |
| GRANIT-213 | Package Consumer | TST/CI/BM/PKG/AFR：独立安装、重定位、依赖闭包及许可证。 | 212 | 185 |
| GRANIT-214 | Legacy Retirement | TST/CI/BM/PKG/AFR：按 AFR 退役旧架构，不删除未经授权数据。 | 001 | 185, 174 |
| GRANIT-215 | Docs Examples | TST/CI/BM/PKG/AFR：正式公共 API、Target 及独立示例。 | 173 | 185 |
| GRANIT-216 | Release Review | TST/CI/BM/PKG/AFR：完整必需契约、发布证据及固定 Pin。不等待 Gneiss 实现。 | — | 200, 201, 203, 204, 205, 206, 207, 208, 209, 210, 211, 213, 214, 215 |

## 实施规则索引

编号沿用 GIP。开发流程和权限以[仓库规范](../../AGENTS.md)为准。

- GIP01：稳定任务 ID
- GIP02：任务与契约分离
- GIP03：任务与软件版本分离
- GIP04：预留编号
- GIP05：依赖决定顺序
- GIP06：明确范围
- GIP07：明确非目标
- GIP08：关联契约
- GIP09：验收条件
- GIP10：000 只读
- GIP11：核对 HEAD
- GIP12：不重复任务
- GIP13：真实 GPU 完成优先
- GIP14：离屏三角形及回读是集成检查点，不替代 GPU Core 或完整版本验收
- GIP15：高级能力非必需
- GIP16：工具链提前验证
- GIP17：首版 retained snapshot
- GIP18：Unlit 验证解耦
- GIP19：全程测试
- GIP20：仓库归属分离
- GIP21：跨仓库授权
- GIP22：架构计划状态分离
- GIP23：支持单任务、相关批次及持续实施。按[开发流程](../guides/development.md)执行，当前项目完整版本验收才结束
- GIP24：Implemented 与 Verified 分离
- GIP25：未测不算通过
- GIP26：允许合并退役
- GIP27：独立退役验收
- GIP28：按仓库授权边界处理提交、推送和发布
