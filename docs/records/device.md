<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 交接初查、设备与无窗口绘制

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## 压缩纹理与块布局

2026-12-22，本地开发提交 `99751d25`。Windows Clang 共享 Release 27/27、
静态 Debug 28/28，均含安装消费、父工程和压力测试。Emscripten 单元测试 21/21，
安装与依赖检查 3/3。宿主 Shader Tools 4/4，复用同一 Slang 程序的 SPIR-V 和 WGSL。

[采样用例](../../tests/backends/common/sample_views.inc)将固定端点块写入六层纹理，
从单层视图回读并逐字节比较，同时从 2D Array 和 Cube 采样到 RGBA8。
线性红色通道要求相等，sRGB 和光照转换允许一个量化单位。BC7 的 6×6 mip 用偏移 8、
行距 48 验证 88 字节成功、87 字节失败，另测非对齐起点、右下边缘覆盖与批次余量。
新增纯黑样本暴露 CPU 参考值缺失 sRGB 暗部线性段，补齐后沿原路径复验。

| 环境 | 实际通过采样和回读 | 限制 |
|---|---|---|
| Windows Vulkan | R8、RG8、RGBA8 线性与 sRGB、BC1/3/5/7、BC7 sRGB、ASTC 6×6、ETC2 RGB8 | 请求验证层，日志未见 VUID |
| Chrome WebGPU 默认 Intel Gen9 | 同上除 ASTC 和 ETC2 | 两族未启用，验证拒绝路径 |
| Chrome WebGPU SwiftShader | 与 Vulkan 同一组 | 软件适配器，不能证明移动硬件行为 |

Chrome 的父工程构建和独立部署均取得 `gpu-live-ok`。额外强制 Chrome 使用 Vulkan
的实验在申请适配器时失败（stage=1、code=21），该组合未通过验收。
未逐一实测所有 ASTC 块尺寸和 sRGB 变体，未执行 Linux 与远端候选矩阵。

## 数组、Cube 与深度采样

2026-12-22，`0f2870d8` 的[采样用例](../../tests/backends/common/sample_views.inc)
在 Windows Clang Vulkan 和 Emscripten 构建的 Chrome WebGPU 运行。
两端分别从双目标库和当前端单目标库执行同一程序，输出 `single-sampling-ok`、
`array-cube-depth-ok`、`device-rebuild-ok` 和 `gpu-live-ok`。Vulkan 请求启用
Khronos 验证层，日志中未见 VUID。设备重建标记来自已有生命周期回归。

同一存储取第一级 mip 的六面与数组视图。缺最后一层时提交拒绝，补齐后释放外部所有者再提交。
逐像素检查两行六列的逆序层、六个方向和两种深度比较结果。面内颜色恒定，不能据此
证明面内 UV 旋转或接缝过滤。另测深度读写重叠、采样器类别与视图维度错误。

宿主四项测试通过，包含 Slang、spirv-val、Tint 回译和归档基准比对。
共享 Release 的 23 项非包装、非压力检查和静态 Debug 的 27 项非压力检查通过。
共享安装部署检查在新增单目标分支前通过，之后用父工程复跑含单目标的双端消费者。
以上是本地阶段验证，未执行发布矩阵。

## 镜像斜面像素复验

2026-12-22，`bff7e8f5` 在 Windows 重新生成测试归档，标准程序库未变。
Shader Tools 四项测试通过，包含 SPIR-V 校验、WGSL 经 Tint 回译、双目标反射与归档比对。
Windows Clang 共享 Release 的安装、部署和父工程检查通过，静态 Debug 的 27 项非压力测试通过。
原生 Vulkan 和 Chrome WebGPU（重新链接的 Emscripten 父工程）均输出 `raster-slope-clamp-ok` 与 `gpu-live-ok`。

[镜像斜面](../../tests/shader_tools/mirrored_slope.slang)按顺时针正面绘制。
深度随像素横坐标每列增加 1/32，与 0.75 作严格大于比较。蓝色使用 4 倍斜率，
红色将偏移钳制为 1/32。第 8 行的第 18、21、23 列（从零计）分别保持黑色、
显示蓝色和红色。两端此次都支持钳制，未在缺少该能力的硬件上复验。

## 设备限制与光栅状态复验

2026-12-22，`c65b9b66` 的开发验证。Windows Clang 共享 Release 通过 23 项非打包、
非压力测试及独立打包检查。静态 Debug 通过全部 27 项非压力测试。两种配置均启用
`GRANIT_GPU_TEST_LIVE`。共享部署程序在并行编译期间首次于材质阶段超过 35 秒，
单独复跑通过。增加深度像素用例后，原时限下完整打包检查通过，超时原因未确定。

[生命周期消费者](../../tests/backends/common/lifecycle.cpp)核对设备限制申请失败及后续重试、
格式查询、预检和创建的一致性。新[绘制场景](../../tests/backends/common/pipeline.inc)
使用已有 Slang 程序库中的 distant，在 Vulkan 和 Chrome WebGPU 分别读取 SPIR-V 和 WGSL。
切换绕序后蓝色片元被剔除，深度为 0.75 的三角形加正偏移后未覆盖原红色。
Web 的安装与父工程检查及 Chrome 部署测试先通过，新增深度像素断言后重建 Web 父工程，
在 Chrome 再次得到 `texture-caps-ok`、`forward-pixels-ok` 和 `gpu-live-ok`。

未重新编译着色器源码。非零斜率与钳制参与创建，未单独证明斜面和钳制的像素效果。
未运行 Linux、压力矩阵或发布候选验收。

## Gneiss 交付核对

### 窗口输出复验

Windows Clang Debug 共享库，开启 `GRANIT_BUILD_EXAMPLES` 和 `GRANIT_GPU_TEST_LIVE`。
14 项测试通过，包含 `viewer.present`、`viewer.live`、取消和安装消费。
另在 Intel UHD Graphics 630 上加载 Vulkan 验证层运行 `--present-smoke`，未见验证错误。
测试检查提交接纳、呈现结果和左窗关闭后的右窗输出路径。只在离屏用例比较像素，
不据此认定窗口色彩管理、增强路径或其他平台已通过。

### 初次审计复验范围

Windows Clang Debug 共享库，`GRANIT_BUILD_EXAMPLES=ON`。将根工程和 Caors 分别安装，
用 [GPU 消费者](../../tests/packaging/gpu/CMakeLists.txt) 的 `GranitGPU_DIR` 和 `caors_DIR`
指定两份安装包，打开 `GPU_TEST_LIVE`。6 项通过，包含 Vulkan 实机、启动和双窗口。
根工程 11 项测试分两批通过，含 `granit.gpu.packaging`。其中父工程的
[`gpu.shared_runtime`](../../tests/packaging/gpu/host.cpp) 比较宿主和插件中 Caors
错误域的地址并通过，覆盖该测试进程。未运行实际 Gneiss 宿主。本轮未复验 Linux、
浏览器、静态库、增强呈现或真实设备丢失。其余能力依据分节记录与源码核对。

## 当前入口

GRANIT-000 的基线核对与 GRANIT-001 的[模块处置](../design/reconstruction.md)已完成。
GRANIT-002 的[独立构建入口](../guides/build.md#构建-gpu-core)已建立。
003 已完成[运行库接入](../design/caors-integration.md)。
004 已验证提交契约。005、006 已完成模拟后端与故障注入。007 已验证日志不可用时的错误报告和回收。
M0 的 000–007 已按原范围完成。M1 的 010–012 已验证内部资源契约。已完成
[公共调用评审](../design/public-api.md#使用侧评审结论)，013–016 已实现无窗口初始化和默认队列检查。
[设备复审](../design/gpu/device-api.md#独立消费者复审)的三项问题已修复。Chrome 注入异常丢失通知，
先关闭和先推进均在排空后保留故障。硬件真实丢失未复现。

### 023–025 M1 验收

025 按无窗口设备与生命周期范围通过。复现入口见[构建指南](../guides/build.md#验证无窗口设备)。
[公共 API 复审](../design/public-api.md#今天能调用什么)区分独立消费和内部生产者。

| 证据 | 实际覆盖 |
|---|---|
| T1 内部 | 010–012、017–022 的资源表与状态机验证跨设备、失效、拒绝与接纳不明、乱序、共享保活、故障和排空。 |
| 023 Windows Vulkan | 静态和动态各用父工程、迁移安装包跑正常与首次启动退出。另用静态程序提交一次真实命令，前三轮延后读取 Fence，确认载荷未释放，随后只退休和析构一次。这只控制观察时点，不推断 GPU 忙了三轮。SDK 1.4.321.1 的 Khronos 验证层在 9 次运行均确认加载，未见验证错误。 |
| 024 Chrome 158.0.8127.108 | Emscripten 5.0.6、emdawnwebgpu v20251002.162335、单线程。两种消费者各四组，静态提交三组，共 11 组。正常提交等待无关宿主定时器后才交付真实完成通知。两种丢失注入均先看到失败，放行通知后才退休、排空。 |
| 退出顺序 | 首次请求推进一次即关闭，取到取消，仍保留实例。浏览器先收到独立定时器事件，再继续推进。最后一轮确认工作记录已析构、设备和实例排空，才停止宿主推进。无普通绘制帧。 |

丢失为通知注入，接纳不明用可控后端覆盖。未触发真实驱动丢失，未覆盖 Linux、呈现或业务数据。
公开提交、读写与内容验证见 [048 无窗口验收](#048-无窗口验收)。

### 021–022 关闭和丢失

- 021 的[独立消费者](../../tests/backends/common/lifecycle.cpp)验证设备局部关闭、其他设备继续使用、
  实例整体排空和停止接纳。[提交用例](../../tests/backends/common/progress.cpp)在提交后停止普通工作，
  仅靠宿主事件推进。故障和排空按[公共快照](../design/gpu/device-api.md#关闭和设备丢失)分别判断。
- 022 的[可控后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖接纳不明、同轮丢失、迟到通知、
  先解除执行载荷再等待回调。Chrome 通过[测试页](../guides/build.md#验证无窗口设备)注入丢失，
  只用公开结果判断故障。在途用例延迟真实完成通知，验证先失败、再排空。
- Vulkan 正常提交在 Windows 上实测。按[设备丢失规则](https://docs.vulkan.org/spec/latest/chapters/devsandqueues.html#devsandqueues-lost-device)
  区分提交与零超时 Fence 等待。仅后者返回丢失时解除对应使用，不发布成功。
  未在驱动上触发真实丢失。两端生命周期验收见上节。

### 017–020 提交观察与退休

[调用方式](../design/gpu/submission-retirement.md#017020-从调用方观察一次提交)和
[状态机](../../src/gpu/command/timeline.cpp)已接入默认队列。生产提交的入口仍在内部。

- 017–018 的[契约测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖跨队列、乱序、失败缺口、
  槽位和序号耗尽、回滚与隔离。最后一个观察者可先离开，历史副本可跨越设备释放。
- 019 的[静态验证程序](../../tests/backends/common/progress.cpp)在 Windows Vulkan 和 Chrome WebGPU
  各提交一个最小命令缓冲，立即关闭，靠宿主推进至排空，再读取成功终态。
  原生启用 `GRANIT_GPU_TEST_LIVE` 后运行 `granit.gpu.progress`。浏览器用 localhost
  提供构建目录的 `contract-tests/progress.html`，成功输出 `gpu-live-ok`。
- 020 在宿主线程同步销毁原生命令。契约测试分别跟踪安全证明、执行载荷解除、通知记录析构
  和共享 4096 字节测试页的预算归还。真实上传页分配器接入后还需用业务负载回验。
  缺少安全证明时保留记录，可能持续等待。故障交错见上节。

#### 早期设计推演

[调用示例](../design/gpu/submission-retirement.md#017020-从调用方观察一次提交)区分单项终态、
队列前缀与安全回收。以下为独立的单线程设计模型。

两条队列的 A1、A2、B1 共用一份资源。每项各有一次终态交付和一次独立的使用结束证明，
再加入一次撤销 A2 的两个观察者之一。枚举七个事件的全部顺序与三项各自的成功或失败，
共 40,320 种。逐步核对队列内连续成功前缀、跨队列隔离和共享资源最后一次解除。
模型均在三份使用结束证明到齐时释放一次。该模型未执行 Granit 状态机，不覆盖真实后端、
回调静默或销毁线程。

### 013–016 无窗口设备与默认队列

[设备公共头](../../include/granit/gpu/device.h)使用 Caors 结果类型。
[独立消费者](../../tests/backends/common/lifecycle.cpp)在父工程与迁移安装目录只链接 `granit::gpu`。
复现方法见[无窗口设备验证](../guides/build.md#验证无窗口设备)。

- 013 在首次推进前取消，验证重复操作、关闭后拒绝新请求、后端启动后丢弃请求仍能排空。
- 014 用无法满足的缓冲区限制请求 Adapter，检查错误分类。重新选择不依赖 Surface。
- 015 从默认和显式 Adapter 两条路径创建设备。检查启用限制、超限拒绝及两个设备独立关闭。
- 016 移动设备后保留队列归属，跨设备、非法操作和关闭后检查均失败。队列实际提交在 040 回验，
  不同队列的完成值隔离在 017–019 验证。

[模拟生命周期](../../tests/unit/gpu/mock/lifecycle_test.cpp)链接真实请求状态机与测试后端，
覆盖交付前取消、失败重试和旧回调、丢失、超过单轮预算后继续排空。驱动实际丢失和
永久未静默仍未验证。Windows Clang 共享与静态使用 Vulkan，Emscripten 静态在 Node
验证非硬件路径，真实设备另用 Chrome 验证。Linux 未运行。未提交绘制或计算工作。

### 启动与退出的顺序推演

针对[请求语义](../design/gpu/device-api.md)，用单请求模型枚举一次后端返回、回调静默、
取消、丢弃请求、实例关闭、两次取值和一次推进的顺序。约束返回先于静默，两次取值按序，
最后补一次推进。成功与失败各 10,080 种。成功时 1,392 种交付一次，8,688 种未交付，
模拟对象均只销毁一次。失败时不交付设备。所有序列最终都包含关闭和回调静默。

这是设计推演。模型没有运行 Granit 代码，也不覆盖永久未静默、真实并发、多个设备或平台唤醒。
实际验收见 013–016 及后续任务。

### 从调用方复核已完成项

| 编号 | 已有证据 | 公共使用侧仍需验证 |
|---|---|---|
| 000–001 | 基线、模块处置和复用边界 | 仅作设计输入，无可调用功能 |
| 002–003 | [独立消费者](../../tests/packaging/gpu/main.cpp)通过公开头调用 `compiled_backend()`、`runtime_version_matches()` | 只证明构建选择和版本匹配。运行时探测与创建设备见 013–016 |
| 004–006 | 内部提交契约、模拟完成及故障注入 | 019–025 验证完成和清理，040–048 由用户代码判断重试与业务结果 |
| 007 | 模拟设备故障与真实日志缓冲 | 015、022 验证用户在没有日志时仍能从公开结果判断创建失败或设备丢失 |
| 010–012 | 设备域、资源记录、内部 Owner 与借用 | 030–031 验证公开创建与移交，039–048 验证录制、重试、回读及实际寿命 |

以上接口范围只指 `granit::gpu`。下文的内部证据不能用来关闭最右列。

### 010–012 设备身份与资源保活验证

[资源测试](../../tests/unit/gpu/core/resource_test.cpp)覆盖[所有权与借用](../design/gpu/resource-ownership.md)的内部实现。

- 010 用两个设备域和同址重建验证跨域及旧代拒绝，资源类型由编译期区分。
- 011 检查创建中断、表项搬移、槽位复用和最后一次释放。Windows 另用拒绝分配的内存资源
  验证插入异常后的回收。Emscripten 默认关闭异常捕获，未执行该异常用例。
- 012 检查 Owner 移交、设备先销毁、旧引用失效，以及两条队列共用资源时的延迟释放。
  已录制命令在 Owner 析构后仍可提交，回调失败后等到确认使用结束才回收。

Windows Clang 共享和静态、Emscripten 静态（Node）的 granit.gpu.resource 均通过。
范围为单个 Caors Runtime 内的 CPU 表和模拟队列，未验证跨插件身份、并发关闭或原生销毁域。

### 007 诊断验证

[诊断测试](../../tests/unit/gpu/mock/diagnostics_test.cpp)用模拟设备和 Caors 的真实日志缓冲验证
[错误归属](../design/diagnostics-testing.md#实施摘要)。关闭接收、缓冲关闭或满载时，业务记录
仍保留失败原因和操作身份，确认安全后仅释放一次。设备销毁后可以读取已缓冲的错误。
Windows Clang 共享和静态、Emscripten 静态（Node）的 granit.gpu.diagnostics 各通过
3 个用例、79 条断言。模拟身份只用于 T1，真实设备身份与后端回调留给 M1 验证。

### 006 故障注入验证

[故障测试](../../tests/unit/gpu/mock/fault_test.cpp)在取得资源后、预留记录时、提交返回时及回调登记和交付时
注入失败。拒绝不占序号，接纳不明时停止受影响队列，回调失败只报告一次终态。
重复清理后按资源核对释放次数。Windows Clang 共享和静态、Emscripten 静态（Node）的
granit.gpu.fault 均通过。结果限于 T1，未覆盖真实驱动或多线程竞争。

### 005 模拟队列验证

[模拟后端](../../tests/unit/gpu/mock/mock_backend.h)只用于 T1 测试。测试线程显式交付事件，
[重放用例](../../tests/unit/gpu/mock/mock_backend_test.cpp)对照预期序列核对跨队列共享资源、
乱序完成、重复通知及设备丢失后的清理。Windows Clang 共享和静态、Emscripten 静态
（Node）的 granit.gpu.mock 均通过。没有运行真实 GPU 队列。

### 004 提交契约验证

[内部契约](../design/gpu/submission-retirement.md)按可证明的接纳范围移交资源。
[计数测试](../../tests/unit/gpu/core/submission_test.cpp)覆盖本地拒绝、未入队时的命令消费差异、
已接纳与接纳不明的保活，以及多次调用部分接纳。Windows Clang 共享和静态、
Emscripten 静态（Node）各通过 4 个用例、60 条断言。测试由 CPU 模拟后端返回值及
安全释放时点，真实队列的接纳证据、设备丢失与完成通知仍需后续验证。

### 003 运行库消费验证

Windows Clang 23.1.7 共享和静态、Emscripten 5.0.6 静态均使用 Release 和默认异常配置。
父工程、迁移安装、数学与错误语义测试通过。Web 使用 Node 执行测试，另以 Chrome 158
运行安装消费者。错误摘要、缺少运行库、构建模块版本不符、安装包链接模式冲突及左手系
GLM 配置分别被拒绝。未运行 Linux 和跨插件身份测试。复现入口见[构建指南](../guides/build.md)。

### 002 构建验证范围

[消费者检查](../../tests/packaging/check_gpu_core.cmake)覆盖独立配置、父工程接入、安装迁移、
后端不匹配、关闭后端、依赖缺失及 Web 共享库拒绝。Windows Clang 23.1.7 共享和静态、
Emscripten 5.0.6 静态配置通过。共享与 Web 使用固定源码，Windows 静态使用单独安装的
CaorsBuild。Web 消费者在 Node 25.1 和 Chrome 158 运行了编译后端查询。
Linux 尚未运行。这里不包含运行库接入、设备创建、GPU 完成或像素验收。
完整平台与分发验证仍由 211–213 负责。

## M2 无窗口绘制和计算 · GCR/GRO/GSR/GSH/GBP/GMT

### 048 无窗口验收

[独立消费者](../../tests/backends/common/lifecycle.cpp)只通过公共头和导出目标完成设备启动、
资源与管线创建、录制、提交、读回、内容比较和关闭。复现见[构建指南](../guides/build.md#验证无窗口设备)。
当前范围为单条命令独立提交、单颜色附件、静态第零组读入和基础传输。

| 任务 | 调用侧证据 |
|---|---|
| 030 Buffer | [请求与借用](../design/gpu/resource-api.md)。检查越界、用途、偏移、设备归属与失效身份。移动后可用原借用，重置后拒绝新增依赖。046 的颜色输入和 047 的计算缓冲区在提交前释放 Owner，仍能读回正确内容。 |
| 031 Texture View | 先拒绝非法层与 mip，再创建有效视图。释放原纹理后仍能用不同层的视图绘制、采样和回读。046 的第二次绘制验证前一次的实际写入。 |
| 032 Sampler | [采样器请求](../design/gpu/resource-api.md#采样器请求)覆盖过滤、寻址、比较创建与错误枚举。普通绑定拒绝比较采样器。释放采样器后仍通过绑定组读取颜色。 |
| 033 Shader Module | [目标代码](../design/rendering/shader.md#033-从目标代码请求模块)覆盖临时输入、目标不符、损坏的 SPIR-V、错误 WGSL、取消和入口匹配。 |
| 034–036 布局与绑定组 | [显式绑定](../design/gpu/binding-pipeline.md#显式绑定的调用路径)覆盖布局复用、独立身份、重复项、对齐、跨设备、显式接口、实际入口和组序。释放绑定组后仍能提交。 |
| 037–038 图形和计算管线 | [管线创建](../design/gpu/binding-pipeline.md#从入口创建管线)拒绝错误阶段、缺失入口、采样数、缺组及范围不足。核对工作组边界，提交前释放管线。 |
| 039–040 录制和提交 | [直接录制](../design/gpu/command-recording.md#039040-从录制到提交)覆盖原生双线程与浏览器独立录制器、反序提交、错误队列重试、消费后拒绝重提、完成观察和关闭归还。 |
| 041–043 通道与访问 | [通道检查](../design/gpu/command-recording.md#通道录制与提交检查)拒绝嵌套、错误通道、未结束录制和附件自采样。覆盖跨提交补写、范围合并、层隔离、候选回滚与先前接纳保留。 |
| 044–045 上传和回读 | [传输接口](../design/gpu/memory-transfer.md#基础上传与回读)验证临时输入、共享字节输入、异步映射、行填充剥离和设备关闭后 CPU 数据寿命。 |
| 046 离屏三角形 | 第 1 级 mip 的 32×16 图像。上传红色，先采样透明黑，核对三角形内部 (8,12) 红色及外部 (8,3)、(31,15) 透明黑。交换输入和附件后采样红色，核对 (8,12) 变绿。 |
| 047 无窗口计算 | 分两段上传 7、8、9、10。仅后半段有效时拒绝提交，前半段补齐后重试同一命令。按元素计算三倍加索引，逐项核对 21、25、29、33。 |

[可控后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)补充拒绝、接纳不明、安全释放、前序失败、
映射失败和设备丢失。两个设备的默认队列分别验证归属和完成前缀。
[无帧推进](../../tests/backends/common/progress.cpp)覆盖放弃观察和通知延后。
048 按上述无窗口范围通过。Windows Clang 静态 8/8、共享 7/7，父工程及安装消费者
共四组启用 Vulkan 验证层，未见同步或接口错误。Emscripten 静态 7/7，另在 Chrome
单线程 WebGPU 完成十组消费者运行与三组进度运行。仅正常与缓冲区错误恢复路径核对实际内容。
未复现驱动真实丢失，Linux 运行仍由平台矩阵补验。当前不覆盖深度比较绘制、
多附件、细粒度同步、传输池或窗口呈现。
