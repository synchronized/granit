<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# GPU 性能分析专题 v0.1.2 验收

2026-12-17，起点 `e981204d`，本地实现 `797e8ad6`。上游 Caors 0.17.0、
Tracy 0.15.0，缓存归档 SHA-256
`3d57da54aa67d7875da1e8fecd0bd5957675cef73c27dd52bffb6ab8d290a5e6`。
Windows Clang 23.1.7 Release，Intel UHD Graphics 630，图形队列 36 位，
周期约 83.333 ns。Chrome 158.0.8127.108，WebGPU，Emscripten Release 静态。
[宿主接入](../guides/gpu-profiling.md) · [设计](../design/diagnostics-testing.md#gpu-性能分析专题-v012)。

**原始专题未全部完成。** 0.76.0 交付通道耗时、完成样本曲线和 CPU 区间。
原生时间线有明确反例，按决策暂缓。图合并、物理别名切换随对应执行器能力复验。
补测使用 Windows Clang Release，8 项单元测试通过，实机 101 条样本无丢失。
表中路径相对本机 `build/`，日志和二进制捕获不入库。除另注外成功命令退出 0。
早期安装、抓帧和性能测量在同一分支实施期间取得，后续补充了自定义区间查询准备、
图资源名称和边界测试，不能将早期数据视为对最终提交的逐字节验收。

## 范围与交付判断

| 项目 | 类别 | 结果与剩余事项 |
|---|---|---|
| GT01 | 必需 | 原生 CPU、静态及共享安装和曲线已验证，见 V1、V8。 |
| GT02 | 必需 | 分组、Marker、名称复制及缓存命中已验证。物理别名切换见 V10。 |
| GT03 | 必需 | 双端实测和主动禁用已验证，真实缺少特性的硬件与跨时钟注入见 V2、V3。 |
| GT04 | 必需 | V4–V6、V9 已验证。丢失与部分接纳采用注入。 |
| GT05 | 必需 | 独立通道、图裁剪与复用已验证。图合并缺口见 V7。 |
| GT06 | 必需 | 五组基准、真实曲线与消费指南已交付。矩阵缺口仍影响整体验收。 |
| GT07-A | 研究 | P1–P4 实测否定直接采用原生路径。缺少图形 Viewer 逐事件复核和重连故障定位。 |
| GT07-B | 条件 | 未触发。P2、P3 不通过，且未获正式适配授权。两项前提均满足后再评估。 |
| GT-RD | 条件 | 触发并通过。检测到 RenderDoc 1.47、可用 Vulkan 层和设备，外部捕获与回放成功。 |
| GT-X | 排除 | 无主动捕获 SDK、公开查询池、动态改名、Web Client、历史重放或多订阅。 |

## 验收矩阵

| 用例 | 实测与证据 | 缺口及复验条件 |
|---|---|---|
| V1 | NONE 共享 10/10，双关闭 8/8。TRACY DETAILED 共享 15/15，静态安装和生命周期 2/2。共享进程枚举到一个 TracyClient.dll，静态基准无该 DLL。 | 无 profiling 目标的父工程编译通过，原生平台限 Windows。 |
| V2 | Vulkan 4 Render、1 Compute、3 自定义。Chrome 4 Render、1 Compute，主动禁用报告 unsupported 且图像与双窗口通过。无窗口 Vulkan 基准独立执行。 | 主动禁用验证降级，未换用真实无特性适配器。 |
| V3 | 8 位 254→2、零值、跨整周期、倒退和无有效位测试通过。Web 实测过合法 0 ns。 | 每对数据取自同一录制器的同一查询池，跨设备 stop 被拒绝。追加注入跨录制块与空来源数据对，均拒绝换算。 |
| V4 | 反序提交、放弃、嵌套、映射未结束时丢失、图部分接纳与未知提交，检查在途和终态。 | 使用 Mock 注入异常，未破坏真实设备。 |
| V5 | A 停止后 B 开始，A 迟到，重复停止 A 失败。32 块占满跳过，1025 条无人收集丢弃 1 条且块已归还。 | 无。 |
| V6 | 500 条按身份验证 256 + 244，零长度不消费，空批次仍有在途。 | 无。 |
| V7 | 同一图执行三次，首次关闭，再两次开启。复用 0/1/1，只有 visible 各一条，执行身份不同。独立 GPU Core 见 V2。 | 当前执行器按命令创建物理通道，无跨逻辑通道合并路径。实现合并后须对照开启和关闭。 |
| V8 | 下表与真实捕获。 | 单机单轮，仅作可复现样本。 |
| V9 | 在入队后扣减前暂停，原生第二线程无法取得锁。计数饱和、队列满、重复身份替代缺样通过。 | Web 单线程只核对发布点计数，线程竞争在 Windows 验证。 |
| V10 | 临时纹理名称销毁后可检查。管线不同名称保持首名。关闭标签仍得到带名耗时。 | 当前图按资源拥有对象，缺少物理别名切换实测。具备该复用路径后补验。 |

`gt-external-last_frame7.rdc` 使用 qrenderdoc Python 的 ExecuteAndInject 启动独立消费者
`lifecycle.exe --live surfaces`，QueueCapture 选第 7 帧，回放枚举动作和资源。
`rd-last-read.txt` 中事件 35 为 draw group、36 为 prepare、38 为 Render、45 为绘制，
含 Render Graph、canvas.0，复用管线保留 Viewer triangle，未被 Alias 覆盖。

## 构建与复现

- `cmake --preset windows-clang-release`、`cmake --build --preset windows-clang-release`，
  设 `GRANIT_CANDIDATE=ON` 后运行 `ctest --preset windows-clang-release --output-on-failure`。
  `gtct5.log` 10/10，`gtfocus.log` 的 `granit_gpu_contract "[profile],[graph]"`
  18 例 3912 断言。早期双窗口测试与 Web 编译并行时超时，单独重试和完整复测通过，
  未放宽超时。
- 同样运行 `emscripten-release`，`gtweb6.log` 9/9。通过本地 HTTP 提供
  `consumer-check/isolated`，Chrome 带 `--enable-unsafe-webgpu` 打开
  `lifecycle.html?surfaces`，Render 417、9249、7917、8750 ns，Compute 10750 ns。
  再加 `&no-timestamps`，`gt-disabled6.log` 含 gpu-timestamps-unsupported、
  image-regression-ok、surface-pair-ok、gpu-live-ok。早期大栈数组改为堆缓冲。
  新增竞争测试在单线程 Web 创建线程中止，改为同点计数检查后单元 7/7，再跑完整矩阵。
- 按[宿主指南](../guides/gpu-profiling.md)配置共享 `017tracy` 和全静态 `gtstatic`。
  `ctest --test-dir build/017tracy` 见 `gttracy.log`，静态加
  `-R "packaging|lifecycle"` 见 `gtstatic-ct.log`。静态首次因安装测试拒绝私有
  LINK_ONLY 失败，限定允许已配置的 profiling 目标，保留公共头宏泄漏检查。
  `gtclip.log` 为 NONE 双关闭。静态 TRACY 依次切换 Labels 和 Profiling，
  每次重编 `granit_gpu_contract granit_profile_benchmark` 再跑
  `ctest --test-dir build/gtstatic -R "granit.gpu.lifecycle|granit.render_graph.definition"`。
  日志 `gt-{OFF,ON}-{OFF,ON}.log` 各 2/2。
  首轮 PowerShell 参数未展开，废弃该轮，以日志尾部 CMakeCache 实值为准。
- `gt-noclient.log` 使用临时父工程显式导入已安装 Caors 的 Runtime、Foundation、
  Glm 与聚合 Targets，断言无 caors::profiling 或 Tracy::TracyClient。
  `cmake --build build/gt-noclient/out --target granit_render_graph` 离线构建 GPU 和图成功。
- 在两个终端先运行 `tracy-capture -a 127.0.0.1 -s 15 -o run.tracy`，再启动
  `build/017tracy/consumer-check/isolated/lifecycle.exe --live`。
  `tracy-csvexport run.tracy` 核对 CPU，追加 `-u -p` 导出曲线。
  `gt-1797485371886272800.tracy` 实测 render.pass.record 398、
  render.graph.record 55、gpu.submit 197，GPU Render 6333、11083、10167、10750 ns，
  GPU Compute 20917 ns。静态 `gt-1797486404234829300.tracy` 导出 101 点。
  另用 Tracy Profiler 0.15.0 打开共享捕获，主线程区间、4 个 Render 点和
  1 个 Compute 点与 CSV 一致。此复核仅针对完成样本曲线。

## V8 固定负载

[基准](../../benchmarks/profiling/benchmark.cpp)运行 `granit_profile_benchmark baseline`
或 `gpu`。TRACY 模式启动上述采集器。共享 Release，256×256 清屏，预热 8 次，
测量 101 次。为逐项核对提交，基准每轮只允许一项在途。P50/P95 是宿主录制到
观察完成并消费的微秒数。查询峰值按在途区间数乘二，非池预分配量。

| 模式 | 每秒提交 | P50 | P95 | 查询峰值 | 丢样 |
|---|---:|---:|---:|---:|---:|
| NONE 无标签 | 1584.83 | 632.300 | 788.300 | 0 | 0 |
| 仅标签 | 1387.72 | 704.600 | 828.000 | 0 | 0 |
| 仅 CPU Tracy | 2063.62 | 473.200 | 606.800 | 0 | 0 |
| 仅 GPU | 1511.97 | 633.900 | 819.300 | 2 | 0 |
| 联合 | 1283.87 | 755.600 | 950.900 | 2 | 0 |

CPU 和联合捕获为 `gt-1797486108280231900.tracy` 与 `gt-1797486140390243800.tracy`。
联合导出 101 点。单轮波动大，不能据此推断埋点提速或给出固定成本。
`gtbench4.log` 中 gpu、duplicate、unsupported 三种输入均退出 0，分别符合
complete、incomplete、unsupported。后两者不进入性能表。

## GT07-A 独立时间线探针

[探针](../../tests/profiling/timeline.cpp)不链接到产品。在独立实验进程使用 Vulkan SDK、
与共享 Client 相同的宏和头，先后执行原生与自管查询。只有实验对照使用队列等待。

```powershell
$tracy=(Get-ChildItem vendor/cache/sources/Tracy/*/public -Directory | Select-Object -First 1).FullName
clang++ -std=c++20 -O2 -DNDEBUG -DTRACY_ENABLE -DTRACY_IMPORTS -DTRACY_ON_DEMAND -DTRACY_NO_CALLSTACK `
  -DTRACY_NO_SYSTEM_TRACING -DTRACY_NO_CODE_TRANSFER -DTRACY_NO_BROADCAST -DTRACY_NO_VSYNC_CAPTURE -DTRACY_ONLY_LOCALHOST `
  "-I$tracy" "-I$env:VULKAN_SDK/Include" tests/profiling/timeline.cpp `
  "$env:VULKAN_SDK/Lib/vulkan-1.lib" build/017tracy/_deps/caors-build/tracy/TracyClient.lib `
  -o build/017tracy/bin/gt_timeline.exe
```

先启动上述采集器，时限 8 秒，再运行 `build/017tracy/bin/gt_timeline.exe <模式>`，
用 `tracy-csvexport -g` 导出。早期连接超时退出 3，延长连接准备窗口后成功。
本地文件前缀为 `gt-probe-<模式>-<编号>`，对应 txt、tracy 和 csv。
固定版本 TracyVulkan.hpp 在事件中写入 8 位 context 和 16 位 queryId。
实际复用验证为自管槽 4、5，未穷举原生 ID 回绕。

| 探针 | 输入与证据 | 结论 |
|---|---|---|
| P1 | normal 1797485748195588800，工作线程 A 内嵌 child，主线程 B。两条路径各写 6 次，原生 111111。 | A 3166、child 833、B 1333 ns。两轮独立，不比较绝对位置。 |
| P2 | reverse 1797485736715022500，先提交 B，000011→111111，导出 B、child、A。drop 1797485739725512900，放弃 A，三次 000011，CSV 仅表头。 | B 已执行，自管 B 为 59934929240→59934929250。原生路径无法交付 B。不能强制补交 A。部分接纳另见 V4。 |
| P3 | calibrated 1797485741820009000，启用 EXT_calibrated_timestamps，A 3250、child 833、B 1250 ns。reconnect 首份 gt-reconnect-17974863588603676001.tracy 成功。 | 第二次 capture 退出 3221225477（0xC0000005），无第二份文件。探针退出 0，未确定崩溃根因。 |
| P4 | fault 1797486820413473500，回读接口两次注入 VK_ERROR_DEVICE_LOST 并清空可用位，CSV 无有效区间。探针、采集和导出均退出 0。 | 真实设备正常，自管 B 4182009545→4182009556，重用后 4182012028→4182012038。正常关闭见 P1，运行库丢失退休见 V4。 |

重连实验先启动探针，录制后断开首个 2 秒连接，在断开期间提交 A、B，
间隔约 600 ms 建立第二个 4 秒连接才回读。探针输出 disconnected、reconnected、
111111、11。此模式可能令采集进程异常退出，未加入日常测试。已有反例足以阻止
正式接入。若重新研究，需要可隔离旧会话、可丢弃未提交事件的机制，复验 P1–P4 和
图形 Viewer 后再作决策。原生时间线失败不影响按完成时刻发布耗时数值。
