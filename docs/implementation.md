<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 重建实施清单

[目标设计](design/README.md) · [阶段与出口](roadmap.md) · [验收矩阵](design/diagnostics-testing.md)

## 当前入口

GRANIT-000 的基线核对与 GRANIT-001 的[模块处置](design/reconstruction.md)已完成。
GRANIT-002 的[独立构建入口](guides/build.md#单独构建重建中的-gpu-core)已建立。
下表中已完成的前置编号指向本节的证据。003 已完成[运行库接入](design/caors-integration.md)。
004 已验证提交契约。005、006 已完成模拟后端与故障注入。007 已验证日志不可用时的错误报告和回收。
M0 的 000–007 已按原范围完成。M1 的 010–012 已验证内部资源契约。已完成
[公共调用评审](design/public-api.md#使用侧评审结论)，013–016 已实现无窗口初始化和默认队列检查。
[设备复审](design/gpu/device-api.md#独立消费者复审)的三项问题已修复。Chrome 注入异常丢失通知，
先关闭和先推进均在排空后保留故障。硬件真实丢失未复现。

### 023–025 M1 验收

025 按无窗口设备与生命周期范围通过。复现入口见[构建指南](guides/build.md#验证无窗口设备)。
[公共 API 复审](design/public-api.md#今天能调用什么)区分独立消费和内部生产者。

| 证据 | 实际覆盖 |
|---|---|
| T1 内部 | 010–012、017–022 的资源表与状态机验证跨设备、失效、拒绝与接纳不明、乱序、共享保活、故障和排空。 |
| 023 Windows Vulkan | 静态和动态各用父工程、迁移安装包跑正常与首次启动退出。另用静态程序提交一次真实命令，前三轮延后读取 Fence，确认载荷未释放，随后只退休和析构一次。这只控制观察时点，不推断 GPU 忙了三轮。SDK 1.4.321.1 的 Khronos 验证层在 9 次运行均确认加载，未见验证错误。 |
| 024 Chrome 158.0.8127.108 | Emscripten 5.0.6、emdawnwebgpu v20251002.162335、单线程。两种消费者各四组，静态提交三组，共 11 组。正常提交等待无关宿主定时器后才交付真实完成通知。两种丢失注入均先看到失败，放行通知后才退休、排空。 |
| 退出顺序 | 首次请求推进一次即关闭，取到取消，仍保留实例。浏览器先收到独立定时器事件，再继续推进。最后一轮确认工作记录已析构、设备和实例排空，才停止宿主推进。无普通绘制帧。 |

丢失为通知注入，接纳不明用可控后端覆盖。未触发真实驱动丢失，未覆盖 Linux、呈现或业务数据。
公开提交、读写与内容验证见 [048 无窗口验收](#048-无窗口验收)。

### 021–022 关闭和丢失

- 021 的[独立消费者](../tests/packaging/gpu/lifecycle.cpp)验证设备局部关闭、其他设备继续使用、
  实例整体排空和停止接纳。[提交用例](../tests/gpu/backends/progress.cpp)在提交后停止普通工作，
  仅靠宿主事件推进。故障和排空按[公共快照](design/gpu/device-api.md#关闭和设备丢失)分别判断。
- 022 的[可控后端](../tests/gpu/mock/lifecycle_test.cpp)覆盖接纳不明、同轮丢失、迟到通知、
  先解除执行载荷再等待回调。Chrome 通过[测试页](guides/build.md#验证无窗口设备)注入丢失，
  只用公开结果判断故障。在途用例延迟真实完成通知，验证先失败、再排空。
- Vulkan 正常提交在 Windows 上实测。按[设备丢失规则](https://docs.vulkan.org/spec/latest/chapters/devsandqueues.html#devsandqueues-lost-device)
  区分提交与零超时 Fence 等待。仅后者返回丢失时解除对应使用，不发布成功。
  未在驱动上触发真实丢失。两端生命周期验收见上节。

### 017–020 提交观察与退休

[调用方式](design/gpu/submission-retirement.md#017020-从调用方观察一次提交)和
[状态机](../src/gpu/command/timeline.cpp)已接入默认队列。生产提交的入口仍在内部。

- 017–018 的[契约测试](../tests/gpu/mock/lifecycle_test.cpp)覆盖跨队列、乱序、失败缺口、
  槽位和序号耗尽、回滚与隔离。最后一个观察者可先离开，历史副本可跨越设备释放。
- 019 的[静态验证程序](../tests/gpu/backends/progress.cpp)在 Windows Vulkan 和 Chrome WebGPU
  各提交一个最小命令缓冲，立即关闭，靠宿主推进至排空，再读取成功终态。
  原生启用 `GRANIT_GPU_TEST_LIVE` 后运行 `granit.gpu.progress`。浏览器用 localhost
  提供构建目录的 `contract-tests/progress.html`，成功输出 `gpu-live-ok`。
- 020 在宿主线程同步销毁原生命令。契约测试分别跟踪安全证明、执行载荷解除、通知记录析构
  和共享 4096 字节测试页的预算归还。真实上传页分配器接入后还需用业务负载回验。
  缺少安全证明时保留记录，可能持续等待。故障交错见上节。

#### 早期设计推演

[调用示例](design/gpu/submission-retirement.md#017020-从调用方观察一次提交)区分单项终态、
队列前缀与安全回收。以下为独立的单线程设计模型。

两条队列的 A1、A2、B1 共用一份资源。每项各有一次终态交付和一次独立的使用结束证明，
再加入一次撤销 A2 的两个观察者之一。枚举七个事件的全部顺序与三项各自的成功或失败，
共 40,320 种。逐步核对队列内连续成功前缀、跨队列隔离和共享资源最后一次解除。
模型均在三份使用结束证明到齐时释放一次。该模型未执行 Granit 状态机，不覆盖真实后端、
回调静默或销毁线程。

### 013–016 无窗口设备与默认队列

[设备公共头](../include/granit/gpu/device.h)使用 Caors 结果类型。
[独立消费者](../tests/packaging/gpu/lifecycle.cpp)在父工程与迁移安装目录只链接 `granit::gpu`。
复现方法见[无窗口设备验证](guides/build.md#验证无窗口设备)。

- 013 在首次推进前取消，验证重复操作、关闭后拒绝新请求、后端启动后丢弃请求仍能排空。
- 014 用无法满足的缓冲区限制请求 Adapter，检查错误分类。重新选择不依赖 Surface。
- 015 从默认和显式 Adapter 两条路径创建设备。检查启用限制、超限拒绝及两个设备独立关闭。
- 016 移动设备后保留队列归属，跨设备、非法操作和关闭后检查均失败。队列实际提交在 040 回验，
  不同队列的完成值隔离在 017–019 验证。

[模拟生命周期](../tests/gpu/mock/lifecycle_test.cpp)链接真实请求状态机与测试后端，
覆盖交付前取消、失败重试和旧回调、丢失、超过单轮预算后继续排空。驱动实际丢失和
永久未静默仍未验证。Windows Clang 共享与静态使用 Vulkan，Emscripten 静态在 Node
验证非硬件路径，真实设备另用 Chrome 验证。Linux 未运行。未提交绘制或计算工作。

### 启动与退出的顺序推演

针对[请求语义](design/gpu/device-api.md)，用单请求模型枚举一次后端返回、回调静默、
取消、丢弃请求、实例关闭、两次取值和一次推进的顺序。约束返回先于静默，两次取值按序，
最后补一次推进。成功与失败各 10,080 种。成功时 1,392 种交付一次，8,688 种未交付，
模拟对象均只销毁一次。失败时不交付设备。所有序列最终都包含关闭和回调静默。

这是设计推演。模型没有运行 Granit 代码，也不覆盖永久未静默、真实并发、多个设备或平台唤醒。
实际验收见 013–016 及后续任务。

### 从调用方复核已完成项

| 编号 | 已有证据 | 公共使用侧仍需验证 |
|---|---|---|
| 000–001 | 基线、模块处置和复用边界 | 仅作设计输入，无可调用功能 |
| 002–003 | [独立消费者](../tests/packaging/gpu/main.cpp)通过公开头调用 `compiled_backend()`、`runtime_version_matches()` | 只证明构建选择和版本匹配。运行时探测与创建设备见 013–016 |
| 004–006 | 内部提交契约、模拟完成及故障注入 | 019–025 验证完成和清理，040–048 由用户代码判断重试与业务结果 |
| 007 | 模拟设备故障与真实日志缓冲 | 015、022 验证用户在没有日志时仍能从公开结果判断创建失败或设备丢失 |
| 010–012 | 设备域、资源记录、内部 Owner 与借用 | 030–031 验证公开创建与移交，039–048 验证录制、重试、回读及实际寿命 |

以上接口范围只指重建目标 `granit::gpu`。现行 SDK 单独维护。下文的内部证据不能用来关闭最右列。

### 010–012 设备身份与资源保活验证

[资源测试](../tests/gpu/core/resource_test.cpp)覆盖[所有权与借用](design/gpu/resource-ownership.md)的内部实现。

- 010 用两个设备域和同址重建验证跨域及旧代拒绝，资源类型由编译期区分。
- 011 检查创建中断、表项搬移、槽位复用和最后一次释放。Windows 另用拒绝分配的内存资源
  验证插入异常后的回收。Emscripten 默认关闭异常捕获，未执行该异常用例。
- 012 检查 Owner 移交、设备先销毁、旧引用失效，以及两条队列共用资源时的延迟释放。
  已录制命令在 Owner 析构后仍可提交，回调失败后等到确认使用结束才回收。

Windows Clang 共享和静态、Emscripten 静态（Node）的 granit.gpu.resource 均通过。
范围为单个 Caors Runtime 内的 CPU 表和模拟队列，未验证跨插件身份、并发关闭或原生销毁域。

### 007 诊断验证

[诊断测试](../tests/gpu/mock/diagnostics_test.cpp)用模拟设备和 Caors 的真实日志缓冲验证
[错误归属](design/diagnostics-testing.md#实施摘要)。关闭接收、缓冲关闭或满载时，业务记录
仍保留失败原因和操作身份，确认安全后仅释放一次。设备销毁后可以读取已缓冲的错误。
Windows Clang 共享和静态、Emscripten 静态（Node）的 granit.gpu.diagnostics 各通过
3 个用例、79 条断言。模拟身份只用于 T1，真实设备身份与后端回调留给 M1 验证。

### 006 故障注入验证

[故障测试](../tests/gpu/mock/fault_test.cpp)在取得资源后、预留记录时、提交返回时及回调登记和交付时
注入失败。拒绝不占序号，接纳不明时停止受影响队列，回调失败只报告一次终态。
重复清理后按资源核对释放次数。Windows Clang 共享和静态、Emscripten 静态（Node）的
granit.gpu.fault 均通过。结果限于 T1，未覆盖真实驱动或多线程竞争。

### 005 模拟队列验证

[模拟后端](../tests/gpu/mock/mock_backend.h)只用于 T1 测试。测试线程显式交付事件，
[重放用例](../tests/gpu/mock/mock_backend_test.cpp)对照预期序列核对跨队列共享资源、
乱序完成、重复通知及设备丢失后的清理。Windows Clang 共享和静态、Emscripten 静态
（Node）的 granit.gpu.mock 均通过。没有运行真实 GPU 队列。

### 004 提交契约验证

[内部契约](design/gpu/submission-retirement.md)按可证明的接纳范围移交资源。
[计数测试](../tests/gpu/core/submission_test.cpp)覆盖本地拒绝、未入队时的命令消费差异、
已接纳与接纳不明的保活，以及多次调用部分接纳。Windows Clang 共享和静态、
Emscripten 静态（Node）各通过 4 个用例、60 条断言。测试由 CPU 模拟后端返回值及
安全释放时点，真实队列的接纳证据、设备丢失与完成通知仍需后续验证。

### 003 运行库消费验证

Windows Clang 23.1.7 共享和静态、Emscripten 5.0.6 静态均使用 Release 和默认异常配置。
父工程、迁移安装、数学与错误语义测试通过。Web 使用 Node 执行测试，另以 Chrome 158
运行安装消费者。错误摘要、缺少运行库、构建模块版本不符、安装包链接模式冲突及左手系
GLM 配置分别被拒绝。未运行 Linux 和跨插件身份测试。复现入口见[构建指南](guides/build.md)。

### 002 构建验证范围

[消费者检查](../tests/packaging/check_gpu_core.cmake)覆盖独立配置、父工程接入、安装迁移、
后端不匹配、关闭后端、依赖缺失及 Web 共享库拒绝。Windows Clang 23.1.7 共享和静态、
Emscripten 5.0.6 静态配置通过。共享与 Web 使用固定源码，Windows 静态使用单独安装的
CaorsBuild。Web 消费者在 Node 25.1 和 Chrome 158 运行了编译后端查询。
Linux 尚未运行。这里不包含运行库接入、设备创建、GPU 完成或像素验收。
完整平台与分发验证仍由 211–213 负责。

## Gneiss 交付缺口核对

核对基线为 Granit `dc895c0e`、Gneiss `d4cb62f0` 与 v0.269 的 F03、GIP。
下表按相同证据合并连续编号，每项只计一次。174 项必需任务中，43 项在已通过的
M0–M2 范围内，108 项属于正在收口的 M3–M7，23 项属于 M8–M9。
阶段通过只覆盖当时声明的范围。后两组已有实现和测试，不能将 131 项视为待开发量。
四项可选能力另列。正式交接以 216 固定可消费版本为准，不等待 Gneiss 实现。

| 编号 | 核对结果 | 证据与剩余检查 |
|---|---|---|
| 000–007 | 已验证 | 基线、处置、构建和可控后端见当前入口。跨平台分发归 211–213。 |
| 010–025 | 已验证 | 025 覆盖双后端设备生命周期。故障注入与真实设备丢失需分开报告。 |
| 030–048 | 已验证 | 048 覆盖无窗口绘制、计算、回读及失败路径。 |
| 050–056、061–062 | 已实现，有实机证据 | [窗口消费者](../tests/packaging/gpu/lifecycle.cpp)覆盖桌面双窗口，浏览器另有双 Canvas 记录。补 Linux 窗口实测。 |
| 057–059、063 | 部分验证 | 补增强路径实机呈现 Fence、重建与末帧关闭、故障证据；复核临时资源的 CPU 借用是否阻止槽复用。 |
| 070–078 | 已实现 | 对照分配预算与实际占用，复验在途上传、回读取消和乱序回收。 |
| 079–085 | 已实现 | 汇总布局复用、动态偏移、单次创建、无缓存及预热失败路径。 |
| 086–090 | 已实现 | [同源 HLSL 检查](../tests/shader_tools/portable.py)与运行时消费者已有覆盖。双目标结果见下文 094。 |
| 094 | 已验证便携路径 | Windows Vulkan 与浏览器 WebGPU 分别验证实际分配、传输、布局和同源输出。范围见 M4。 |
| 100–110 | 已实现 | [图编译测试](../tests/render_graph/compile_test.cpp)覆盖依赖、裁剪和寿命。 |
| 111–117 | 已实现 | [图消费者](../tests/packaging/gpu/graph_case.h)和 M7 绘制已有覆盖。按真实附件与绑定复核计划重用、拒绝和池化。 |
| 118 | 已验证 | 串行单队列图覆盖双后端执行、重绑与回读，模拟接纳不明及分批退休。 |
| 120–135 | 已实现 | [材质与场景消费者](../tests/packaging/gpu/material_case.h)覆盖替换、旧版本和快照保活。 |
| 136–147 | 已实现 | 远近视图、分批、Feature、历史和需求反馈已有分项测试。Windows 双窗口组合见下文。 |
| 148 | 已验证 | 双后端核对旧快照与材质像素，场景测试覆盖两种视图关闭顺序。 |
| 150–162 | 已实现 | [标准绘制消费者](../tests/packaging/gpu/unlit_case.h)与 M7 各节记录覆盖光照、阴影、环境及透明。 |
| 163–172 | 已实现 | 汇总后处理、Canvas、文字、调试绘制、拾取、ImGui 与 Forward 的输出及失败测试。 |
| 173–174 | 部分验证 | [Viewer](../examples/model_viewer/main.cpp)验证静态 glTF、相机、离屏输出与 Windows 双窗呈现。063 和标准效果验收尚未收齐。 |
| 180 | 已验证 | Windows 共享与 Web 静态安装消费者覆盖启动、绘制、失败和退出。 |
| 181 | 已验证 | 独立宿主从 SDK 编译 HLSL，同一份双目标制品由两端安装消费者使用。 |
| 182–183 | 已验证 | 两端安装消费者覆盖场景更新后旧快照保活、自定义特性的组合与缺失输入。 |
| 184 | 已验证 | 双后端核对缺级拒绝与补齐、离散 LOD、单来源撤销和新旧分配峰值。 |
| 185 | 已验证 | 180–184 覆盖公开接口与安装消费，隔离部署另验 213。 |
| 200–201 | 已验证 | 从资源、命令和已接纳提交查询有界保活路径，覆盖身份失效和诊断副本寿命。 |
| 202–203 | 部分验证 | 分层结果见 M9。063、174 仍未收齐，真实驱动丢失未复现。 |
| 204 | 未找到必需 Marker 入口 | 验证命令标记。外部捕获按平台能力单列。 |
| 205–206 | 部分验证 | 已有像素断言和容量测试。补图像容差基线与长时间压力、退出释放记录。 |
| 207–210 | 未找到新版完整基准 | 分别记录图编译执行、材质发布、场景快照和传输吞吐。旧版基准不计入。 |
| 211–213 | 部分验证 | 已有平台和[安装迁移测试](../tests/packaging/check_gpu_core.cmake)。补同一候选版本的平台、链接模式、运行闭包与许可证核对。 |
| 214–215 | 部分实现 | 旧版入口已隔离。核对旧版工作流路径、退役范围、正式公共目标与独立示例。 |
| 216 | 未达到交接条件 | 补齐必需证据后复核 Pin、摘要、许可证及实际交付内容。 |
| 060 | 可选，部分验证 | SDL3 适配器已有 Win32 消费证据，不要求 GPU Core 链接 SDL3。 |
| 091–093 | 可选，未找到完整公共实现 | 内部资源槽不等同于公开资源表。时间戳和分析器启用时另验。 |

### 优先核对的使用路径

1. Windows 已验证[图输出到交换链](design/rendering/render-graph.md#输出到交换链)。
   [Viewer 双窗测试](guides/model-viewer.md#新架构桌面示例)按 GSC26–27、GWP20/41 共享
   Snapshot 和 Device，验证不同尺寸的 View 分别提交、暂停、恢复与独立关闭。
   原离屏测试仍负责像素比较。待复验其他目标平台及延迟退休时的资源占用。
2. 补 057 的增强路径和 063 的跨平台证据，分开记录模拟故障与真实故障。
3. 按已验证的 094、118、148 和 185 继续核对 174 与交付矩阵。Gneiss 的 World 同步、资产调度和
   实际接入仍由消费方负责。两仓均固定 Caors 0.15.0，仍需核验最终进程运行库身份。

### 窗口输出复验

Windows Clang Debug 共享库，开启 `GRANIT_BUILD_EXAMPLES` 和 `GRANIT_GPU_TEST_LIVE`。
14 项测试通过，包含 `viewer.present`、`viewer.live`、取消和安装消费。
另在 Intel UHD Graphics 630 上加载 Vulkan 验证层运行 `--present-smoke`，未见验证错误。
测试检查提交接纳、呈现结果和左窗关闭后的右窗输出路径。只在离屏用例比较像素，
不据此认定窗口色彩管理、增强路径或其他平台已通过。

### 初次审计复验范围

Windows Clang Debug 共享库，`GRANIT_BUILD_EXAMPLES=ON`。将根工程和 Caors 分别安装，
用 [GPU 消费者](../tests/packaging/gpu/CMakeLists.txt) 的 `GranitGPU_DIR` 和 `caors_DIR`
指定两份安装包，打开 `GPU_TEST_LIVE`。6 项通过，包含 Vulkan 实机、启动和双窗口。
根工程 11 项测试分两批通过，含 `granit.gpu.packaging`。其中父工程的
[`gpu.shared_runtime`](../tests/packaging/gpu/host.cpp) 比较宿主和插件中 Caors
错误域的地址并通过，覆盖该测试进程。未运行实际 Gneiss 宿主。本轮未复验 Linux、
浏览器、静态库、增强呈现或真实设备丢失。其余能力依据分节记录与源码核对。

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

按[公共 API 使用与验收](design/public-api.md)逐项区分设计、内部实现、公共功能和集成证据。
面向用户的任务在编码前写调用样例，交付时附仅依赖公共接口的独立消费者及成功、失败观察结果。
只有内部测试时保留公共部分待验。纯内部任务记录下游验证位置，无需增加公开接口。
这一要求适用于后续各阶段。首个调用场景随对应能力实施，180–185 汇总独立应用，215 整理正式示例。

013–016 的消费者按阶段扩展。先从无窗口入口验证启动、主动取消与直接退出，
保留实例直到必要回调完成。取消排序与最后推进者按[设备草案](design/gpu/device-api.md)评审，
具体试验见[验收矩阵](design/diagnostics-testing.md)。013–015 先证明初始化清理，设备完整排空在 021–025 回验。
025 汇总两端运行和关闭证据。030–031 先验证创建与借用，
依赖后续录制、提交和回读的检查放在 039–048，保留对应回验项。技术输入可在回验前供下游使用，
避免等待后续任务才开始开发。

### 本轮核对的依据

- 根构建已接入 CaorsBuild 和 Caors。002 检查构建隔离，003 验证实际运行库消费。
- 046 和 047 需要可用的命令、管线和传输契约，同时要有 025 的双后端生命周期证据。
  技术输入可提前联调，不能据此跳过验收。180 使用 048 的真实绘制与计算结果。
- 202 组合各阶段证据，211 另做平台运行。213 需要可用的安装配置和 185 的消费结果。
  214 的退役和 215 的示例分别验收，最终都由 216 复核。
- 未增加候选表之外的前置。接纳不明和无帧推进见[生命周期验收](design/diagnostics-testing.md)。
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
| 002/003 | 从清洁目录分别作为独立工程、父工程子项目构建。仅消费 Core，检查不传播 SDL3、Jobs 或宿主编译器。预置固定依赖后断网复建，缺依赖时明确失败。现行入口见[构建指南](guides/build.md)，新目标按实际配置核对。 |
| 211/212 | Native Vulkan 在支持的静态与共享配置分别完成最终链接和运行。Web 用 Emscripten 静态目标在浏览器验证 WebGPU 与单线程推进。核对禁用或错误后端组合的诊断。宿主工具与目标产物分开。 |
| 213 | 安装到 A，将前缀迁到 B，在看不到原源码、构建树及 A 的环境中仅用导出目标编译独立消费者。运行时仅保留运行闭包，核对动态依赖及 Web 部署文件。移动后仍引用 A 即失败。 |
| 214/215 | 核对旧入口隔离、退役清单及授权，使用实际交付头和目标重建示例。删除材料、提交或发布不属于验收动作。 |
| 216 | 按 PKG01–12 核对版本、提交、工具链、ABI、依赖摘要、实际许可证与 NOTICE、逐文件 SHA256 和外置归档摘要。缺必需证据或有失败时列出阻塞，不签发通过结论。 |

## M2 无窗口绘制和计算 · GCR/GRO/GSR/GSH/GBP/GMT

### 048 无窗口验收

[独立消费者](../tests/packaging/gpu/lifecycle.cpp)只通过公共头和导出目标完成设备启动、
资源与管线创建、录制、提交、读回、内容比较和关闭。复现见[构建指南](guides/build.md#验证无窗口设备)。
当前范围为单条命令独立提交、单颜色附件、静态第零组读入和基础传输。

| 任务 | 调用侧证据 |
|---|---|
| 030 Buffer | [请求与借用](design/gpu/resource-api.md)。检查越界、用途、偏移、设备归属与失效身份。移动后可用原借用，重置后拒绝新增依赖。046 的颜色输入和 047 的计算缓冲区在提交前释放 Owner，仍能读回正确内容。 |
| 031 Texture View | 先拒绝非法层与 mip，再创建有效视图。释放原纹理后仍能用不同层的视图绘制、采样和回读。046 的第二次绘制验证前一次的实际写入。 |
| 032 Sampler | [采样器请求](design/gpu/resource-api.md#采样器请求)覆盖过滤、寻址、比较创建与错误枚举。普通绑定拒绝比较采样器。释放采样器后仍通过绑定组读取颜色。 |
| 033 Shader Module | [目标代码](design/rendering/shader.md#033-从目标代码请求模块)覆盖临时输入、目标不符、损坏的 SPIR-V、错误 WGSL、取消和入口匹配。 |
| 034–036 布局与绑定组 | [显式绑定](design/gpu/binding-pipeline.md#显式绑定的调用路径)覆盖布局复用、独立身份、重复项、对齐、跨设备、显式接口、实际入口和组序。释放绑定组后仍能提交。 |
| 037–038 图形和计算管线 | [管线创建](design/gpu/binding-pipeline.md#从入口创建管线)拒绝错误阶段、缺失入口、采样数、缺组及范围不足。核对工作组边界，提交前释放管线。 |
| 039–040 录制和提交 | [直接录制](design/gpu/command-recording.md#039040-从录制到提交)覆盖原生双线程与浏览器独立录制器、反序提交、错误队列重试、消费后拒绝重提、完成观察和关闭归还。 |
| 041–043 通道与访问 | [通道检查](design/gpu/command-recording.md#通道录制与提交检查)拒绝嵌套、错误通道、未结束录制和附件自采样。覆盖跨提交补写、范围合并、层隔离、候选回滚与先前接纳保留。 |
| 044–045 上传和回读 | [传输接口](design/gpu/memory-transfer.md#基础上传与回读)验证临时输入、共享字节输入、异步映射、行填充剥离和设备关闭后 CPU 数据寿命。 |
| 046 离屏三角形 | 第 1 级 mip 的 32×16 图像。上传红色，先采样透明黑，核对三角形内部 (8,12) 红色及外部 (8,3)、(31,15) 透明黑。交换输入和附件后采样红色，核对 (8,12) 变绿。 |
| 047 无窗口计算 | 分两段上传 7、8、9、10。仅后半段有效时拒绝提交，前半段补齐后重试同一命令。按元素计算三倍加索引，逐项核对 21、25、29、33。 |

[可控后端](../tests/gpu/mock/lifecycle_test.cpp)补充拒绝、接纳不明、安全释放、前序失败、
映射失败和设备丢失。两个设备的默认队列分别验证归属和完成前缀。
[无帧推进](../tests/gpu/backends/progress.cpp)覆盖放弃观察和通知延后。
048 按上述无窗口范围通过。Windows Clang 静态 8/8、共享 7/7，父工程及安装消费者
共四组启用 Vulkan 验证层，未见同步或接口错误。Emscripten 静态 7/7，另在 Chrome
单线程 WebGPU 完成十组消费者运行与三组进度运行。仅正常与缓冲区错误恢复路径核对实际内容。
未复现驱动真实丢失，Linux 运行仍由平台矩阵补验。当前不覆盖深度比较绘制、
多附件、细粒度同步、传输池或窗口呈现。

## M3 帧与呈现 · GFP/GWP

先核对 [M2 使用侧复审](design/public-api.md#m2-使用侧复审)及
[呈现公共 API](design/gpu/presentation-api.md)。055 须在录制和提交时校验取得资格，
沿用 [M2 的提交诊断](design/public-api.md#m2-使用侧复审)区分拒绝原因和命令处置。

050–052 已接入[独立消费者](../tests/packaging/gpu/lifecycle.cpp)。
Windows 用 `lifecycle --live surfaces` 运行双窗口探测，浏览器用
[`lifecycle.html?surfaces`](../tests/packaging/gpu/lifecycle.html) 验证双 Canvas、
不兼容的第二目标和同名替换。两端都要核对默认与显式选择、局部关闭后继续离屏工作、
排空后宿主仍持有窗口。[可控后端](../tests/gpu/mock/lifecycle_test.cpp)覆盖跨实例和
选择过程中关闭。Linux XCB 与 Wayland 实机验收待补。053 复用双目标入口检查实际配置、零宽暂停、
恢复与关闭。另以可控后端验证重配失败后不暴露旧配置。双目标用例还按 BGRA8 离屏绘制、
采样并核对字节顺序。这些检查不计入取得和呈现验收。

054–057 的独立消费者在窗口上检查旧命令拒绝、提交后取消、错误完成点、连续呈现、
重配后重新取得以及末次绘制后直接关闭。浏览器另测跨事件资格失效，复制实际画布核对三角形内部与外部像素。
可控后端检查跨目标混用、重复提交、暂忙后重试和未提交命令阻止排空。
[Vulkan 退休测试](../tests/gpu/backends/vulkan_retirement.cpp)用可控分派表驱动生产代码，
覆盖 KHR 与 EXT 归还、重复取得、逐图像呈现 Fence、末帧排空、目标失效与等待故障。
[生命周期测试](../tests/gpu/mock/lifecycle_test.cpp)验证退休尚未结束时，设备丢失立即
通知设备和实例，其他使用继续阻止释放。复现命令见[构建指南](guides/build.md#验证无窗口设备)。
本机 Intel UHD Graphics 630 未报告交换链 maintenance1，Windows 实机只覆盖基础路径。
增强路径的设备选择和驱动行为、真实设备丢失及 Linux 窗口实测仍待补，057 保持待验收。

058–059 已接入[帧上下文和租约](design/gpu/presentation-api.md#058059-帧上下文与租约)。
独立消费者用同一租约创建两个录制器，回收后再用该槽绘制窗口。
可控后端覆盖双窗口快慢提交、未提交命令、延迟映射、队列容量不足后的重试、
局部关闭和设备丢失。当前按录制与执行引用验证复用，临时缓冲区借用仍待内存服务接入。

060–062 的[复现入口](guides/build.md#验证无窗口设备)覆盖 Windows 原生窗口、可选 SDL3
窗口和浏览器双 Canvas。两个交换链共用设备，左侧呈现后用零尺寸暂停，右侧仍可呈现。
左侧关闭排空后由宿主销毁原生窗口，右侧继续重配、绘制并直接退出。Web 另测替换左侧
Canvas 后拒绝旧引用。SDL3 消费者检查实例未声明来源时创建失败，换用正确实例后可复用窗口。
可控后端延迟左侧退休，按轮核对推进次数，分别在提交前后恢复右侧操作，提交与呈现各一次。

063 部分验证。Windows 基础交换链与 Chrome WebGPU 已运行以上流程。SDL3 实机仅覆盖
Win32，浏览器直接使用 Canvas。057 的增强路径实机、Linux 窗口与真实故障仍待验收，
延迟注入只证明宿主重试行为。

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-050 | Surface Source | 验证宿主来源类型、有效期和失效处理，借用窗口不得被 Granit 销毁。 | 004 | — |
| GRANIT-051 | Instance Surface | 验证 Instance 与 Surface 来源兼容性，创建失败不损坏宿主，依赖解除前不提前释放。 | 050, 013 | — |
| GRANIT-052 | Adapter Support | 针对目标 Surface 查询呈现能力，拒绝不兼容适配器，同时保留合法离屏路径。 | 051, 014 | — |
| GRANIT-053 | Swapchain | 按 Surface 能力选择格式、尺寸与模式。零尺寸暂停或按契约跳过，重建失败不得错误复用旧图像。 | 052, 015 | — |
| GRANIT-054 | Acquisition Lease | GFP07–13/18–19：Move-only Acquisition Lease，验证身份，Present/Cancel 后拒绝非法使用。 | 053 | — |
| GRANIT-055 | Submit Present | GFP14–17：分别记录提交结果、呈现入队与取得资格消费。呈现失败不重提已接纳命令。 | 054, 043 | — |
| GRANIT-056 | Generation | GFP21–25：Generation 重建、旧代停止接纳、按 Backend 能力共存，不隐藏全 Device 等待。 | 053 | — |
| GRANIT-057 | Presentation Retirement | GFP14/22：分别验收[基础与增强路径](design/gpu/frame-presentation.md#vulkan)的提交前后取消、连续重建、目标丢失及末次呈现后直接关闭。验证 GPU 使用结束，增强路径检查呈现 Fence，基础路径检查等待范围、失败处理与无后继帧排空。 | 055, 056, 020 | — |
| GRANIT-058 | Frame Context | 让多个 View 共享临时资源并延迟一个提交，验证 Frame Context 仅在全部相关使用安全后复用，独立于图像索引。 | 020 | — |
| GRANIT-059 | Frame Lease | GFP26–33：Frame Lease/Slot incarnation，未提交命令及 CPU 借用阻止复用，容量独立。 | 058, 040 | — |
| GRANIT-060 | 可选 SDL3 Surface Adapter（不拥有 Window） | 分别构建启用与关闭 SDL3 适配的配置。验证借用窗口、失败解除和多窗口隔离，Core 不传播 SDL3 依赖。 | 051 | — |
| GRANIT-061 | Web Canvas | 在浏览器验证 Canvas 绑定、重配、纹理过期及恢复，末帧后保留事件推进，单目标失败不阻塞事件循环。 | 057, 024 | — |
| GRANIT-062 | 外部宿主多窗口 Presentation 生命周期 | GFP06/20：独立宿主双窗口共享 Device，单窗口不可呈现时另一窗口继续工作。注入清理延迟，验证宿主有界推进、[共享队列暂忙](design/gpu/presentation-api.md#共享队列暂忙)后恢复且不重放。 | 057, 059, 046 | — |
| GRANIT-063 | M3 验收 | GFP/GWP 综合验收：独立宿主、无 Window Core、Web 非阻塞、多窗口及分路径退休。 | — | 061, 062, 025 |

## M4 传输、着色器和管线服务 · GMT/GBP/GSH/GSL/GDT

070–072 已接入[内存意图、预算与上传暂存池](design/gpu/transfer-api.md)。
[独立消费者](../tests/packaging/gpu/lifecycle.cpp)检查偏好与硬要求、跨设备查询、
独立大块上传后立即覆盖源、读回末尾字节、零预算下普通提交和在途统计。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)覆盖共享资源去重、乱序归还、空闲切片复用、
整页释放和预算拒绝。

073–075 已接入[批量上传、纹理布局和映射租约](design/gpu/transfer-api.md)。
独立消费者在第 1 层第 1 级上传带填充的 3×2 纹理，覆盖右下角并逐字节回读。
Vulkan 另测映射写入、GPU 复制、冲突拒绝与映射读取。WebGPU 验证硬要求失败和复制路径。
可控测试覆盖取消、放弃写、刷新失败、设备丢失和关闭等待。直接映射目前仅有 Vulkan 实现。

076–078 已接入[异步回读与流式接纳](design/gpu/transfer-api.md#076078-回读接纳和多级上传)。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)在映射期间放弃回读、单独保留提交观察者，
并用 1、2、4 个提交槽反复验证容量拒绝、乱序回收和普通提交。
[独立消费者](../tests/packaging/gpu/lifecycle.cpp)使用 6×4、3×2、1×1 三级纹理，
核对边缘覆盖、跨层未初始化读取、提交重试及设备排空后的字节。
首版只支持未压缩颜色格式，多次局部写不能替代首次完整初始化。

079–080 已接入[等价布局与独立所有权](design/gpu/binding-pipeline.md#等价布局与独立所有权)。
[设备内索引](../src/gpu/pipeline/pipeline_cache.h)使用 Caors 哈希表，按规范化内容查找弱引用。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)强制哈希碰撞，逐字段核对组布局和组序，
并覆盖在途取消、失败重建、跨设备隔离和清理。
[独立消费者](../tests/packaging/gpu/lifecycle.cpp)用两份顺序不同的等价描述分别创建绑定组和
管线布局，释放布局所有者后继续绘制并回读。

081 已接入[动态偏移与小常量](design/gpu/binding-pipeline.md#动态偏移与小常量)。
绘制和分派按设备对齐与实际绑定范围校验偏移。独立消费者用同一组切换两份颜色常量，
补写缺失区间后重试，并回读非零偏移的 Storage 计算结果。

082–083 已接入[设备内管线复用与在途合并](design/gpu/binding-pipeline.md#同一设备的管线请求)。
可控测试统计后端创建次数，覆盖代码碰撞、独立取消、失败重试和关闭排空。
独立消费者分别释放重复请求得到的计算和图形管线，继续用另一份身份分派、绘制和回读。

084–085 已接入[驱动缓存与预热](design/gpu/binding-pipeline.md#驱动缓存与预热)。
[Vulkan 快照](../src/gpu/backends/vulkan/driver_cache.cpp)核对封装、设备、驱动与负载，
无显式缓存的后端保留普通创建。预热沿用管线请求与独立所有者，按设备限制未交付项。
可控测试覆盖额度、取消与失败重试，独立消费者分别释放和持有预热结果。

086–087 已接入[离线制品与模块复用](design/rendering/shader.md#086087-离线制品与模块复用)。
[公共入口](../include/granit/gpu/shader_library.h)支持无设备加载、按目标查找和独立反射。
可控测试覆盖输入释放、非法布局、候选失败、设备隔离与模块复用。独立消费者以固定
反射样本检查布局并执行计算回读。同源编译验证见下文。

088–090 已接入[宿主编译与定义](design/rendering/shader.md#宿主编译与定义)。
[测试](../tests/shader_tools/host.cpp)验证 Include 依赖、定位诊断与定义引用。
[双目标复验](../tests/shader_tools/portable.py)重新生成制品、比对物理接口及交付样例，
独立消费者运行同源绘制、无绑定计算与运行时 Storage 数组分派，回读核对有效范围和边界。

### 094 便携路径复验

运行库与工具基线为 `096fd2e1`。按[宿主工具指南](guides/build.md#宿主着色器工具)
使用 Windows Clang Debug、Caors 0.15.0、锁定工具包 v20260720.160313。
宿主源码构建、安装工具读取迁移后的 Windows SDK、安装工具读取 Web SDK 三组均通过
`granit.shader.host` 和 `granit.shader.portable`。显式给出缺失的输入目录时编译失败。
比较对象为同源 HLSL 生成的 SPIR-V、WGSL、反射布局和 `examples/common/portable.h`。
运行时消费者使用与生成结果逐字节相符的样例，未验证任意外部资产包的热加载。

- [可控测试](../tests/gpu/mock/lifecycle_test.cpp)覆盖暂存页整体计费、切片复用与整页释放、
  容量不足时的普通提交、取消回读、布局及管线键碰撞、预热和重试。
- [安装消费者](../tests/packaging/gpu/lifecycle.cpp)核对多级纹理、非零偏移绑定、实际回读，
  等待在途计数归零后检查暂存页仍可复用、回读分配已释放。Windows Vulkan 通过驱动缓存
  导出与跨设备检查。WebGPU 报告无驱动缓存，普通创建和绘制继续通过。
- Emscripten 5.0.6 Release 静态安装消费者在 Node 通过 3 项基础测试。
  Chrome 158.0.8127.108 另以 WebGPU 运行基础、双 Canvas、缓冲区错误、启动退出及两种
  丢失注入顺序，六组均到达 `gpu-live-ok`。双 Canvas 检查窗口三角形像素，
  丢失由测试页注入。运行方法见[设备验证](guides/build.md#验证无窗口设备)。

此结论限于 070–090 的当前便携范围。直接映射仅在 Vulkan 验证，WebGPU 走复制路径。
091–093 仍为可选。Linux 和最终交付候选版本另由 211–213 核对。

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
| GRANIT-088 | Compiler | GSH01–08/GSL：按[HLSL 编译基线](design/rendering/shader.md#语言与编译)实现独立于 Device 的宿主编译器，注入 Include Resolver，验证实际目标格式。 | 003 | — |
| GRANIT-089 | Definition IR | 从 Definition IR 验证 pass、property、variant 与 state 的关联。错误引用给出可定位诊断，避免依赖特定文件语法。 | 003 | — |
| GRANIT-090 | Portable Profile | 用同一份 HLSL 源码在声明的 Native 与 Web 目标编译并核对反射和布局。越过 portable 限制应诊断，未运行目标单列。对照 Native Vulkan 的 SPIR-V 与浏览器 WebGPU 的 WGSL 实际输出。 | 086, 088, 089 | — |
| GRANIT-091 | Resource Table | GBP18–29：可选 Resource Table，版本保活、容量、Slot Generation 与保守访问。不阻塞 Explicit Binding。 | 035, 020 | — |
| GRANIT-092 | Timestamp | 可选。验证时间戳支持探测、可用性和时钟域。不可用时继续渲染，不以 CPU 时间填补 GPU 结果。 | 039, 019 | — |
| GRANIT-093 | Profiler | 可选。延迟查询结果并关闭分析，验证异步交付和安全回收，不强制普通帧等待。缺失样本明确标识。 | 092, 076 | — |
| GRANIT-094 | M4 验收 | GMT/GBP/GSH/GSL 综合验收：有界 Transfer、实际 Backing、回读、布局与编译。可选091–093不阻塞 portable。 | — | 077, 078, 080, 081, 084, 085, 087, 090 |

## M5 渲染图 · GRG

100–102 已接入[图定义、逻辑版本与导入预检](design/rendering/render-graph.md#100102-从导入资源开始)。
[定义测试](../tests/render_graph/definition_test.cpp)覆盖旧读、冲突写、跨图和失败后修正。
[独立消费者](../tests/packaging/gpu/lifecycle.cpp)用真实资源检查槽位重绑、别名、描述和失效。
预检检查资源身份与描述，实际内容和录制寿命见下方执行验证。

103–110 已接入[临时资源与计划](design/rendering/render-graph.md#103110-临时资源与计划)。
[编译测试](../tests/render_graph/compile_test.cpp)检查版本、范围、循环、稳定顺序、裁剪、
寿命和回调所有权。独立消费者从安装包及父工程调用计划检查和录制校验。

111–118 的[执行与复用](design/rendering/render-graph.md#111117-执行与复用)覆盖串行单队列路径。
[独立消费者](../tests/packaging/gpu/graph_case.h)在 Vulkan 与浏览器上检查未初始化拒绝、
补写重试、重绑回读、过期引用、单级单层附件和禁止重放。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)验证设备预算不足时释放部分分配、
在途不复用及退休后复用。094 同批桌面与浏览器安装消费者均观察到 `graph-execution-ok`、
`geometry-retained-ok`、`material-publication-ok` 和 `forward-pixels-ok`。
绘制覆盖标准场景及后处理。118 的模拟测试让同一计划先接纳一批，再返回接纳不明。
第二批不能重放，观察点仍指向第一批。关闭时分别提供安全证据，确认两批资源独立释放，
最终保留接纳不明故障。此项只验证故障处理，未在真实驱动制造接纳不明。
直接呈现的图输出目前只在 Windows 的 Viewer 验证。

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

120–122 已接入[几何与网格](design/rendering/render-scene.md#120122-几何与网格)。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)核对属性、流、索引范围和共享资源寿命。
[独立消费者](../tests/packaging/gpu/lifecycle.cpp)释放网格后提交录制好的命令并回读索引。
顶点与索引的实际消费见[场景网格绘制](design/rendering/render-pipeline.md#场景网格绘制)。

123–130 已接入[材质定义与发布](design/rendering/material.md#123126-从参数到-uniform)。
[打包与迁移](../tests/rendering/material_test.cpp)核对稳定编号、布局和覆盖策略。
[独立消费者](../tests/packaging/gpu/material_case.h)验证同源 Shader 的新旧绑定与像素回读。
材质入口可用于程序化三角形，标准场景路径按几何布局准备图形管线。

131–138 已接入[场景增量、快照与视图](design/rendering/render-scene.md#131138-增量快照与可见性)。
[场景测试](../tests/rendering/scene_test.cpp)覆盖身份失效、强保证、替换、背压和边界裁剪。
[独立消费者](../tests/packaging/gpu/material_case.h)在场景销毁后保留网格和材质版本，
验证缺级需求与驻留回退，并从快照读取绑定进行像素验证。

139–141 已接入[绘制包、排序与实例数据](design/rendering/render-scene.md#139141-绘制包排序与实例数据)。
独立消费者验证跨设备拒绝、稳定排序、顺序边界、分批上限和矩阵字节布局。
标准不透明路径消费相同的批次，并为每个实例追加世界到裁剪变换后的矩阵。

142–146 已接入[组合管线与历史](design/rendering/render-pipeline.md#142146-使用侧契约)。
[独立消费者](../tests/packaging/gpu/graph_case.h)通过两个特性传递逻辑版本，执行清除与回读。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)覆盖独立实例、历史发布、失效和保活。
历史输出与提交的对应关系由宿主保证，当前不自动从图导出纹理。

147 已接入[视图反馈](design/integration/streaming.md#147-视图反馈)，按来源验证场景和版本。
接收端对局部更新检测缺号，关闭消息独立撤销来源。跨视图需求聚合由宿主负责。

148 的[综合消费者](../tests/packaging/gpu/material_case.h)让远近两个视图消费同一旧快照，
检查已驻留与未驻留的期望级别，撤销远视图后用近视图的材质验证新旧像素。
[场景测试](../tests/rendering/scene_test.cpp)验证慢视图先关闭可解除发布背压，
快视图先关闭也只释放自己的版本。场景换代并销毁后，慢视图仍可将旧快照交给新视图读取。
清除与回读另测，网格经图提交的实测范围见 M7。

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

150–151 已接入[标准颜色材质](design/rendering/material.md#150-标准材质与自定义-hlsl)
和[独立无光照特性](design/rendering/render-pipeline.md#151-独立无光照输出)。
[宿主](../tests/shader_tools/host.cpp)校验[默认](../include/granit/standard/hlsl/unlit.hlsl)
与[自定义](../tests/shader_tools/custom.hlsl)入口的双目标布局。
[独立消费者](../tests/packaging/gpu/unlit_case.h)复用同一组参数，组合绘制与回读并核对像素。
无光照配置使用程序化三角形和只读常量。

152 已接入[独立的深度附件](design/gpu/binding-pipeline.md#152-深度附件)
及[不透明双输出](design/rendering/render-pipeline.md#152-不透明颜色与深度)。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)核对跨设备、尺寸、保留前初始化与管线缓存。
[独立消费者](../tests/packaging/gpu/unlit_case.h)交换远近物体的绘制次序和材质，
验证近处颜色遮挡远处颜色。目前按绘制项分别开启通道，后续项保留前一项的颜色和深度。
程序化入口与网格入口共用此绘制路径。

153–156 已接入[米制世界、光源打包和直接光照](design/rendering/render-pipeline.md#153156-米制世界与直接光照)。
[打包测试](../tests/standard/lighting/lighting_test.cpp)核对容量、单位、方向和非法参数。
[自定义 HLSL 入口](../tests/shader_tools/lit.hlsl)调用安装的光照函数，
[独立消费者](../tests/packaging/gpu/unlit_case.h)在固定着色点验证方向光、点光、聚光、
多光源、无光照自发光和金属响应。验证使用线性 UNORM 目标，这些直接光照用例未覆盖 IBL 或 HDR。

[场景网格绘制](design/rendering/render-pipeline.md#场景网格绘制)使用[顶点流与实例](design/gpu/binding-pipeline.md#顶点流索引与实例)。
独立消费者在释放场景后分别提交非索引、16 位及 32 位索引网格，核对两个实例与间隙的像素。
[可控测试](../tests/gpu/mock/lifecycle_test.cpp)覆盖布局缓存、错误范围、跨设备和提交前初始化。

157–158 接入[标准阴影入口](design/rendering/render-pipeline.md#标准阴影入口)。
[视图测试](../tests/standard/shadow/shadow_test.cpp)覆盖自动分级、稳定性、光源裁剪和非法投影。
[独立消费者](../tests/packaging/gpu/unlit_case.h)用画面外遮挡物验证方向光与聚光阴影、
部分覆盖的过滤边缘、未遮挡区域和自发光，以及重复准备、分辨率改变和主动失效。
阴影与不透明接收、回读共用一个主图。未命中时逐级验证到接收 Pass 的数据依赖，
成功复用时仅保留接收与回读。投影物及接收物的实例上传仍在准备阶段提交。
当前一次接收一个投影光源，使用不透明网格、固定深度偏移和分级独立贴图。
没有遮挡材质的透明度测试、级联间渐变或多光源图集。

159–161 的[环境光与天空](design/rendering/render-pipeline.md#159161-环境光与天空)接受解码后的
线性立方体。[离线测试](../tests/standard/environment/environment_test.cpp)核验标定、制品加载与非法输入。
[消费者](../tests/packaging/gpu/unlit_case.h)从离线制品异步上传，在同一图内组合天空、直接光、
IBL 与可选的级联阴影，回读核对倍率、旋转及遮蔽。这些环境用例使用线性 UNORM，
超过 1 的值会截断。

162 的[标准材质透明绘制](design/rendering/render-pipeline.md#162-标准材质透明绘制)
按冻结的材质模式选择[混合管线](design/gpu/binding-pipeline.md#颜色混合)。
[像素用例](../tests/packaging/gpu/unlit_case.h)交换半透明物体顺序，检查不同深度和相同深度、
裁剪常量、背景透明度和实心遮挡。仅处理标准网格的常量 Alpha，不包含透明纹理或相交面排序。

163 的[线性 HDR 目标](design/rendering/render-pipeline.md#163-线性-hdr-目标)
支持 RGBA16Float 离屏绘制和传输。[消费者](../tests/packaging/gpu/unlit_case.h)
检查前向光照红通道约 3.104、蓝色自发光及 Alpha，并逐字节核对非紧密源行上传与紧密回读。
窗口仍按表面能力选择格式，曝光与色调映射单独验收。

164–166 的[手动曝光与映射](design/rendering/render-pipeline.md#164165-手动曝光与离屏输出)
和[可选 FXAA 与编码](design/rendering/render-pipeline.md#166-可选抗锯齿与输出编码)
通过 [post.h](../include/granit/standard/post/post.h) 独立准备，使用[全屏采样](design/rendering/render-graph.md#全屏采样)
连接实际颜色版本。[消费者](../tests/packaging/gpu/unlit_case.h)复用映射管线调整曝光，
验证预乘、透明黑、边缘覆盖率、单次 sRGB 编码、预算不足和输入缺失。当前为离屏输出，
未覆盖窗口的显示色彩管理。

167 的 [Canvas](../include/granit/standard/canvas/canvas.h) 按[逻辑视口](design/rendering/render-pipeline.md#167-canvas-逻辑视口)
独立绘制或叠加到颜色版本，无需 Scene。[列表测试](../tests/standard/canvas/canvas_test.cpp)
检查索引、颜色、裁剪和有序合批，[消费者](../tests/packaging/gpu/unlit_case.h)回读
1、1.25、2 倍目标，检查纹理混色、裁剪恢复、空层与连续叠加。当前只接受图外纹理。

168 的 [Text](../include/granit/standard/text/text.h) 接收[已定位字形](design/rendering/render-pipeline.md#168-text-与不可变字形)，
按批发布不可变内容。设备[故障用例](../tests/gpu/mock/lifecycle_test.cpp)覆盖冲突、缺字、
预算拒绝、放弃请求和传输失败。[消费者](../tests/packaging/gpu/unlit_case.h)回读跨页字形、
裁剪与覆盖率，换键后释放图集再绘旧图层。当前按变化页整页上传，不包含字体排版后端。

169 的[屏幕图元](../include/granit/standard/debug/debug_draw.h)支持限量批量追加、清空复用和
按顺序转换至 Canvas。[列表测试](../tests/standard/canvas/canvas_test.cpp)覆盖拒绝和退化路径，
[消费者](../tests/packaging/gpu/unlit_case.h)回读线段、三角形与裁剪。[世界空间绘制](design/rendering/render-pipeline.md#世界空间调试绘制)
在色调映射后叠加。两档曝光下对照半透明与实体遮挡、始终可见三角形、跨近面线段与像素宽度。

170 的[单点拾取](../include/granit/standard/picking/picking.h)使用[独立的 1×1 图](design/rendering/render-pipeline.md#170-单点对象拾取)，
跳过半透明和未通过遮罩测试的表面。[消费者](../tests/packaging/gpu/unlit_case.h)覆盖
双视图交错、跨字节编号、近远遮挡、多图元、背景、删除复用与放弃请求。
[模拟设备](../tests/gpu/mock/lifecycle_test.cpp)验证损坏编号、回读失败及提交后更换基线。
当前支持标准静态网格，未提供自定义变形或框选。

171 的[可选 ImGui 适配器](design/integration/window-platform.md#171-imgui-渲染适配)
将宿主绘制转换为 Canvas 图层，负责内部纹理副本。
[独立消费者](../tests/packaging/imgui/CMakeLists.txt)验证错误路径、真实字体图集、
业务图片借用、版本替换以及销毁后的图层重放。局部更新目前按整图上传。

172 的[标准 Forward PBR 配方](design/rendering/render-pipeline.md#172-标准-forward-pbr-配方)
复用管线定义和场景的阴影特性，公开 HDR、深度和后处理输出键。
[安装消费者](../tests/packaging/gpu/unlit_case.h)覆盖两级阴影、IBL、天空和色调映射组合，
另验透明混合、调试叠加、FXAA 与显式编码。

173 的[桌面示例](guides/model-viewer.md#新架构桌面示例)通过安装接口加载静态 glTF，
使用 Forward、阴影、环境和 ImGui，验证相机交互后的离屏输出。交互模式可直接呈现，离屏回读保留用于像素测试。
063 尚未完整验收，双视图在 Linux 和浏览器上的组合仍需独立验证。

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

180–183 按[独立构建步骤](guides/build.md)复验。Windows 宿主使用安装的 ShaderTools
和 Web SDK 的标准 HLSL 生成 `assets/portable.h`，与仓库基准逐字节相同。
显式指定不存在的制品时配置失败。Windows Clang Debug 共享安装消费者 6 项通过，
Web 静态安装消费者在 Node 通过 3 项，Chrome 另跑 6 组 WebGPU 场景。
[图消费者](../tests/packaging/gpu/graph_case.h)核对特性组合、可选跳过、必需输入缺失与回读。
[场景消费者](../tests/packaging/gpu/material_case.h)删除对象并销毁场景后仍从旧版本取得材质，
两端均观察到 `graph-execution-ok`、`material-publication-ok` 和 `forward-pixels-ok`。
此处验证编译期嵌入制品，不涉及 Gneiss 资源包格式。

184 在同一[安装消费者](../tests/packaging/gpu/material_case.h)中检查以下情况。

- 先上传 mip 2、3、0，观察完成后用 2–3 绘制。0–3 缺少第 1 级时提交被拒，
  采样范围覆盖写附件时录制被拒。补齐第 1 级后重提原命令，检查两个重叠只读范围。
  换版后提交旧命令与新命令，分别核对采样结果。这里只验证隐式采样所选基级，
  未直接读取着色器内的视图尺寸。
- 网格只驻留 LOD 1、3。期望 2 时实际选 3。关闭请求 0 的调试视图后拒绝迟到消息，
  游戏视图继续提交期望 2 的局部反馈。场景更新后拒绝旧版本。
- 第二设备资源预算 1 MiB。仅保留旧纹理的单级视图仍占完整分配，再申请同规格纹理被拒。
  改用较小纹理时，Windows Vulkan 的资源计费增量为 614400 + 65536 字节，
  Chrome WebGPU 为 537600 + 65536 字节。释放旧视图后只剩新分配，最后回到基线。
  这些数值来自 `resources.backing`，不代表驱动实际显存占用，也不作为跨设备常量。

185 汇总 180–184，复用 `83e0da68` 的宿主制品生成与缺文件检查。
GPU 改动后重新构建两端 SDK 和独立消费者，正常绘制场景均输出
`streaming-budget-ok` 与 `streaming-mips-lod-ok`。资产选择策略、设备重建后的资产恢复
以及真实 Gneiss 工程接入仍由宿主负责。

| 任务 | 范围 | 验收条件 | 技术输入 | 验收前置 |
|---|---|---|---|---|
| GRANIT-180 | GPU Consumer | GSI/GSC/GRP：独立公共 GPU API 消费者及真实 Backend。复用前序消费者，验证从装包到退出的完整使用流程。 | — | 048 |
| GRANIT-181 | Asset Builder Consumer | GSI/GSC/GRP：独立资源构建消费者，不依赖 Gneiss Cooker。 | 090, 087 | — |
| GRANIT-182 | Scene Consumer | GSI/GSC/GRP：独立 Scene/Snapshot 消费者及旧版本保活。 | 135, 122, 128 | — |
| GRANIT-183 | Feature Consumer | GSI/GSC/GRP：自定义 Feature 消费者及组合验证。 | 144, 114 | — |
| GRANIT-184 | Streaming Consumer | GSI/GSC/GRP：独立需求反馈、Mip/LOD 与驻留消费者。覆盖乱序 mip、离散 LOD、撤销单一来源及新旧分配峰值。 | 147, 078, 077, 122 | — |
| GRANIT-185 | Integration Review | GSI/GSC/GRP：综合独立消费者验收。真实 Gneiss 集成归 Gneiss 阶段。 | — | 180, 181, 182, 183, 184 |

## M9 诊断、分发与最终验收 · GDT/GAC

200–201 的[使用契约](design/diagnostics-testing.md#200201-资源与保活路径)采用调用方数组。
[模拟测试](../tests/gpu/mock/lifecycle_test.cpp)验证零容量、截断、槽位复用、异设备拒绝、
多个身份共享同一底层记录，以及绑定组到视图和父纹理的保活路径。
提交先成功、后安全退休时仍能查到命令使用的纹理。诊断副本跨设备关闭可读，
持有副本期间资源预算归零。范围限于指定根的依赖，不包含全设备枚举。
Windows Clang Debug 共享和静态构建均通过安装与父工程消费检查。Chrome WebGPU
使用 Emscripten Release 静态安装包。三种配置均在索引上传与回读间检查实际保活记录。

202–203 的分层证据如下，整体验收还依赖 063 和 174。

| 层次 | 本次核对 | 证据边界 |
|---|---|---|
| CPU | [资源表](../tests/gpu/core/resource_test.cpp)与[提交契约](../tests/gpu/core/submission_test.cpp) | 身份、代次和提交保活，不依赖驱动 |
| 模拟 | [故障注入](../tests/gpu/mock/fault_test.cpp)、[日志失败](../tests/gpu/mock/diagnostics_test.cpp)与生命周期测试 | 接纳不明后发生设备丢失，首错不变，另记丢失，安全与回调分别排空 |
| Windows Vulkan | [安装消费者](../tests/packaging/gpu/lifecycle.cpp)实际上传和回读索引 | 模型释放后公开身份失效，命令和在途提交仍指向同一记录。未强制触发驱动丢失 |
| WebGPU | Chrome 的常规、双 Canvas 和缓冲区拒绝场景均输出 `resource-inspection-ok` | 两种丢失顺序使用注入。Node 只验证非浏览器入口 |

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

编号沿用 GIP。开发流程和权限以[仓库规范](../AGENTS.md)为准。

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
- GIP23：支持单任务、相关批次及持续实施。按[开发流程](guides/development.md)执行，当前项目完整版本验收才结束
- GIP24：Implemented 与 Verified 分离
- GIP25：未测不算通过
- GIP26：允许合并退役
- GIP27：独立退役验收
- GIP28：按仓库授权边界处理提交、推送和发布
