<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 诊断、回归与基准

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## 007 生产诊断

2026-12-21 至 22 日，在 [v0.82.0 交接审计](v0.82-audit.md)后的开发分支复验
[默认路由](../reference/gpu.md#后端诊断日志)。结果仅覆盖本地源码。

- [生产提交状态机](../../tests/unit/gpu/mock/completion.inc)配合可控执行记录，
  验证拒绝后重试、完成失败和跨设备接纳不明的身份。未配置、路由关闭、宿主释放路由、
  单槽缓冲满时，业务错误仍可读，安全证明和回调分步到达后只退休一次。
- Windows Clang 23.1.7 Vulkan 共享 Release 26/26，静态 Debug 复跑 27/27，含压力测试。
  首轮静态安装消费者 `gpu.lifecycle.surfaces` 在 `phase=24` 推进超时，
  压力测试因依赖失败未运行。原限时单独连跑三次通过，耗时 5.23、1.23、1.91 秒。
  超时原因未确认。补充跨设备测试后复验诊断组。
- [错误着色器探针](../../tests/backends/internal/shader_fault.cpp)在 Vulkan 和 Chrome WebGPU
  均收到一条带设备和操作身份的 `invalid_shader`，相邻有效请求成功。
  Emscripten Release 的[推进探针](../../tests/backends/common/progress.cpp)在 Chrome
  通过正常、先关闭和先推进三种情形。后两种注入丢失通知，分别检查一次设备丢失和一次提交失败，
  并验证安全退休与排空。未触发物理设备故障。

Linux 和同轮 SDK 矩阵留待[候选复验](../plans/implementation.md#gneiss-交付缺口核对)。

### 原生生命周期超时复验

2026-12-22，主线 `08709dec` 的静态 Debug 安装消费者 `gpu.lifecycle.live` 曾在
`phase=18` 超时。单独复跑三次和全套复跑 27/27 均通过。与此前的 `phase=24` 一样，
阶段编号只说明整场预算耗尽时的位置，不能据此确定在哪一步耗尽了预算。

在 `a949630a395fba4c4c4f0756171ddb54792fdb14` 上，用 Windows Clang 静态 Debug
的 Vulkan 安装消费者串行跑 1000 轮。每轮分别启动独立进程执行 `lifecycle.exe --live`
和 `lifecycle.exe --live surfaces`，保留 35 秒推进预算和 45 秒进程限时。
逐次核对退出码、场景完成标记和 `gpu-live-ok`。下表为进程耗时，单位为秒。

| 场景 | 通过 | P50 | P95 | P99 | 最大值 |
|---|---:|---:|---:|---:|---:|
| live | 1000/1000 | 1.1032 | 1.7265 | 4.1768 | 11.7992 |
| surfaces | 1000/1000 | 0.9800 | 1.7745 | 4.9237 | 18.8376 |

第 720 轮两场景运行期间，系统 CPU 采样均值分别约为 98.5% 和 100%，最低可用内存
1088 MiB。系统采样未覆盖全部轮次。两次历史超时均未复现，负载与超时的因果关系未确认。
本地 `build/timeout-diag/serial-a949630a/runs.csv` 的 SHA-256 为
`38785ab85dc5c019efe42f4bba54c90625a9192c0a01d2ff1ecd3df7ce1503a7`。

另在隔离副本中延迟宿主推进，两场景均按预期超时退出。
[超时诊断](../../tests/backends/common/lifecycle.cpp)分别报告材质阶段已推进 237 次、
关闭阶段尚未推进且第二台设备等待清理。注入结果不计入上述 1000 轮。

## M9 诊断、分发与最终验收 · GDT/GAC

211–216 的安装、退役与交接证据见[交付记录](delivery.md)。

200–201 的[使用契约](../design/diagnostics-testing.md#200201-资源与保活路径)采用调用方数组。
[模拟测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证零容量、截断、槽位复用、异设备拒绝、
多个身份共享同一底层记录，以及绑定组到视图和父纹理的保活路径。
提交先成功、后安全退休时仍能查到命令使用的纹理。诊断副本跨设备关闭可读，
持有副本期间资源预算归零。范围限于指定根的依赖，不包含全设备枚举。
Windows Clang Debug 共享和静态构建均通过安装与父工程消费检查。Chrome WebGPU
使用 Emscripten Release 静态安装包。三种配置均在索引上传与回读间检查实际保活记录。

202–203 的分层证据如下。标准效果组合见 [174](rendering.md#174-标准效果与窗口组合)。

| 层次 | 本次核对 | 证据边界 |
|---|---|---|
| CPU | [资源表](../../tests/unit/gpu/core/resource_test.cpp)与[提交契约](../../tests/unit/gpu/core/submission_test.cpp) | 身份、代次和提交保活，不依赖驱动 |
| 模拟 | [故障注入](../../tests/unit/gpu/mock/fault_test.cpp)、[日志失败](../../tests/unit/gpu/mock/diagnostics_test.cpp)与生命周期测试 | 接纳不明后发生设备丢失，首错不变，另记丢失，安全与回调分别排空 |
| Windows Vulkan | [安装消费者](../../tests/backends/common/lifecycle.cpp)实际上传和回读索引 | 模型释放后公开身份失效，命令和在途提交仍指向同一记录。未强制触发驱动丢失 |
| WebGPU | Chrome 的常规、双 Canvas 和缓冲区拒绝场景均输出 `resource-inspection-ok` | 两种丢失顺序使用注入。Node 只验证非浏览器入口 |

### 203 无日志故障报告

以 `c29e37a4` 加本轮[快照报告](../design/diagnostics-testing.md#203-从关闭快照生成故障报告)
改动，Windows Clang Release 共享配置的故障、诊断及生命周期测试共 84 例、7514 条断言。
[生产状态机与模拟后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)不安装日志接收器。
分别先请求关闭或先报告完成失败，随后丢失设备。空缓冲区、差一个字节、恰好容纳、
旧快照重读均按契约返回。接纳不明分支也保留首错，设备丢失后仍等待安全和回调证据，
仅退休一次，其他设备继续接纳。日志禁用、关闭和满载另由模拟队列验证。

- Windows Vulkan 共享 CTest 10/10。静态 Tracy Detailed 配置首次通过 10 项，
  定向构建漏建 `granit_vulkan_retirement`，补建并重跑该项通过。两者均验证安装消费。
- Emscripten Release CTest 9/9。Chrome WebGPU 在 `close-first` 与 `poll-first` 下
  分别运行安装消费者和在途程序。
  前者输出 `fault-report-ok`，后者等待释放通知后输出 `retired-and-drained`，
  四次均输出 `gpu-live-ok`。注入使用测试页 Promise，未触发真实驱动丢失。

### 204 命令调试标记

[命令标记契约](../design/diagnostics-testing.md#204-命令调试标记)通过
[模拟录制器](../../tests/unit/gpu/mock/lifecycle_test.cpp)检查标签长度、非法 UTF-8、非终止子串、
通道切换、失败和消耗后的拒绝，以及仅含标记不能完成录制。
[安装消费者](../../tests/backends/common/lifecycle.cpp)使用 Caors 0.16.0，在通道外、绘制前、
派发前分别插入 `prepare`、`draw`、`dispatch`。

- Windows Clang Debug 共享与静态安装消费者运行 `lifecycle.exe --live` 均输出
  `gpu-live-ok`。共享配置分别启用 Vulkan API Dump 和验证层。前者在
  `vkCmdInsertDebugUtilsLabelEXT` 中记录到三个标签，后者未报告验证错误。
- Emscripten Release 静态安装消费者在 Chrome 运行。临时包装三种 WebGPU 编码器的
  `insertDebugMarker` 并转调原方法，分别观察到对应标签、`forward-pixels-ok` 和 `gpu-live-ok`。
- 未在缺少调试扩展的 Vulkan 驱动上实测降级，未验证外部工具的帧捕获或显示。

### 205 整幅图像回归

使用 Caors 0.16.0 和 [204 的 SDK](#204-命令调试标记)（`a2595200`）重编
[安装消费者](../../tests/regression/rendering/unlit_case.h)。建立基准时比对直接光、方向光阴影、
环境光、透明混合和色调映射五轮 RGBA8 原始回读，Windows Vulkan 与 Chrome WebGPU
逐字节一致。按三角形轮廓、遮挡关系与 3×3 采样可见数核对阴影边缘，保留原采样点断言。

按[整图比较规则](../guides/ci.md#整幅图像回归)复跑 Windows Clang Debug 共享库和
Emscripten Release 静态库，两端均输出 `image-regression-ok` 和 `gpu-live-ok`。
阴影缓存复用帧再次参与比较。两端 unit 分别通过 8 项与 7 项，
[比较器测试](../../tests/unit/standard/image_regression_test.cpp)覆盖容差边界、单像素超差、
Alpha 偏差、透明背景残色和阴影边缘缺失。

五个固定离屏场景仅覆盖部分标准效果。Linux Vulkan 后续结果见[桌面复验](delivery.md#linux-桌面复验)。

### 206 离屏压力与满载关闭

使用 Caors 0.16.0 和 `a2595200` 的 SDK 重编[消费者](../../tests/backends/common/lifecycle.cpp)，
按[压力测试规则](../guides/ci.md#离屏压力测试)验证。每批八个提交槽满后第九条可重试，
全量回读检查通过，三类记账均回零后才进入下一批。最后另提交八条，放弃观察者并关闭。

| 配置 | 结果 |
|---|---|
| Windows Clang Debug Vulkan 动态安装与父工程、静态安装 | 每种配置的五项生命周期测试均通过，含 256 批压力、双窗口与启动退出 |
| Windows Clang Debug Vulkan 静态安装，开启验证层 | 4096 批、36864 次回读后满载关闭，无验证错误 |
| Chrome WebGPU，Emscripten Release 静态安装 | 256 批、2304 次回读后满载关闭，另跑常规场景通过 |

各配置输出 `stress-close in-flight=8`、`stress-drained` 和 `gpu-live-ok`。
资源和回读底层字节的采样峰值分别为 4096、73728。测量限于小纹理离屏清屏与回读，
无法推断驱动物理显存、进程内存或完整场景长期驻留。未跑 Linux Vulkan 或浏览器长测。

### 207–210 原生模块基准

基于 `e02c04a9` 的 Windows x64 Clang 23.1.7 Release 共享安装包、Caors 0.16.0、
Vulkan 离屏设备，按[原生模块基准](../guides/ci.md#原生模块基准)运行。
下表为一次独立串行运行的宿主耗时，单位微秒。

| 计时区间 | P50 | P95 |
|---|---:|---:|
| 207 图编译 | 8.3 | 8.5 |
| 图准备与录制 | 236.0 | 284.6 |
| 图提交调用 | 20.4 | 22.5 |
| 图提交到回读可用 | 636.0 | 831.4 |
| 208 材质准备调用 | 47.0 | 56.4 |
| 准备到就绪 | 594.8 | 769.6 |
| 材质发布 | 28.9 | 40.5 |
| 管线请求到就绪 | 75.4 | 79.5 |
| 209 场景更新 | 146.4 | 168.7 |
| 快照发布 | 95.0 | 108.6 |
| 视图消费 | 43.7 | 56.9 |
| 快照持有至释放前 | 43.7 | 56.9 |
| 210 上传 4 KiB | 611.5 | 780.1 |
| 回读 4 KiB | 687.9 | 851.6 |
| 上传 1 MiB | 907.7 | 1328.1 |
| 回读 1 MiB | 1065.9 | 1178.5 |

快照记账峰值为 196608 字节。1 MiB 串行上传和回读分别为 1101.69 和 938.17 MiB/s。
4 KiB 负载的暂存和回读在途采样分别为 65536 和 4096 字节，1 MiB 负载两者均为 1 MiB。
这些数据只反映当前输入和本机条件，未测饱和带宽或 GPU 时间戳。

共享 Release 消费者七项测试通过，另用 Windows Clang Debug 静态安装包验证四项基准均可运行。
关闭开关时基准测试列表为空。本轮未测 Linux 和浏览器性能，未覆盖完整场景绘制或冷管线创建。

## Caors 容器迁移复验

2026-12-22，Windows Clang 23.1.7，Caors Core 0.20.0，迁移提交 `a27bade7`。
共享 Release 26/26、静态 Debug 27/27、宿主工具 4/4。静态首次与构建并行时双窗口
关闭超过 35 秒，依赖的压力用例未运行。保留原时限单独复跑三次和完整复跑均通过，
尚未定位超时原因。

安装后 Vulkan 消费者 12/12，含插件分配容器、宿主释放。异步消费者 1/1，模型查看器
5/5，无窗口示例 3/3。宿主重新生成的 test 和 standard 归档与仓库样本逐字节一致。
Emscripten 下 Node 单测 26 项、安装消费者 3 项通过。Chrome WebGPU 通过 11 个场景，
含热重载、材质重绑、设备重建和两种丢失处理顺序。丢失由测试注入。

同机对 v0.83.0 和迁移后的共享 Release 分别运行三轮
[`collect.py`](../../benchmarks/collect.py)，每轮 23 组，每组 101 个样本，分位数复算通过。
另对 graph 和 scene 各做六轮新旧交替测量。下表为六轮 P50 的中位数，单位为微秒。

| 区间 | v0.83.0 | 迁移后 |
| --- | ---: | ---: |
| graph.compile | 8.90 | 13.35 |
| graph.prepare_record | 272.50 | 259.85 |
| scene.apply64 | 149.30 | 177.00 |
| scene.snapshot1024 | 98.05 | 111.65 |
| scene.view512 | 43.40 | 48.00 |

图编译六轮均变慢，快照耗时波动较大。尚未单独测量分配器开销或确认活动显卡，
不能据此推断整帧耗时。未覆盖 Linux 和浏览器性能。

## 图编译和场景增量更新复验

2026-12-22，Windows Clang 23.1.7 Release 共享配置，Caors Core 0.20.0。
对照 `c0d15730` 与 `f2295621`，旧版从原提交重编图编译、区间和场景源文件，
复用相同基准入口和其余库。交替八轮，每轮预热 8 次、采样 101 次，单位为微秒。
下表取各轮分位数的中位数。新版另用 collect.py 完成三轮全部 23 组分位数复算。

| 区间 | 原 P50 | 新 P50 | 原 P95 | 新 P95 |
| --- | ---: | ---: | ---: | ---: |
| graph.compile | 13.45 | 4.95 | 15.95 | 5.45 |
| graph.prepare_record | 305.70 | 337.95 | 475.00 | 602.15 |
| scene.apply64 | 174.80 | 8.30 | 203.55 | 10.05 |
| scene.snapshot1024 | 64.35 | 154.05 | 128.55 | 184.95 |
| scene.view512 | 46.75 | 31.95 | 61.65 | 41.85 |

快照仍完整复制。另在基准副本中直接计时，十轮交替，未将分项中位数相加。
更新 64 个对象至发布的 P50 从 271.95 降至 156.40，计入可见性从 319.60 降至
186.35。做过更新后只重复发布从 56.55 升至 147.20。另起进程仅建立基线、从未更新时
从 151.00 变为 149.05。存在与前序操作有关的差异，尚未确定原因。

16,384 个对象的独立可见性探针交替六轮，覆盖 0、1、64、512、8192 和全部可见，
可见数和需求数均正确。半数可见 P50 从 1137.00 降至 994.70，全部可见从 1448.95
升至 1730.80，全部裁剪从 88.00 升至 98.15。首次按需预留上限为 512 项。
未验证整帧收益、Linux 或浏览器性能。

独立计数探针仅统计容器直接向默认资源发出的请求，图编译 128 → 19，纯更新
1026 → 64，可见性 34 → 2。隔离探针在三个候选的嵌套分配处逐个注入失败，检查
序号、内容和临时存储回滚、同序号重试及旧快照。探针未安装进 SDK。

Windows 共享 Release 26/26、静态 Debug 27/27、Vulkan 安装消费者 12/12。
Emscripten 图和场景单测 25 项共 563 个断言、安装消费者 3/3，Chrome WebGPU
11 个场景通过，含双窗口、注入丢失、材质重绑和设备重建。
