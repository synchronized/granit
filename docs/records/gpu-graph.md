<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 呈现、传输与渲染图

[阶段索引](acceptance.md) · 以下为各次验证当时的环境和结果。当前操作见[验证指南](../guides/ci.md)。

## M3 帧与呈现 · GFP/GWP

先核对 [M2 使用侧复审](../design/public-api.md#m2-使用侧复审)及
[呈现公共 API](../design/gpu/presentation-api.md)。055 须在录制和提交时校验取得资格，
沿用 [M2 的提交诊断](../design/public-api.md#m2-使用侧复审)区分拒绝原因和命令处置。

050–052 已接入[独立消费者](../../tests/backends/common/lifecycle.cpp)。
Windows 用 `lifecycle --live surfaces` 运行双窗口探测，浏览器用
[`lifecycle.html?surfaces`](../../tests/backends/common/lifecycle.html) 验证双 Canvas、
不兼容的第二目标和同名替换。两端都要核对默认与显式选择、局部关闭后继续离屏工作、
排空后宿主仍持有窗口。[可控后端](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖跨实例和
选择过程中关闭。Linux XCB 与 Wayland 实机验收待补。053 复用双目标入口检查实际配置、零宽暂停、
恢复与关闭。另以可控后端验证重配失败后不暴露旧配置。双目标用例还按 BGRA8 离屏绘制、
采样并核对字节顺序。这些检查不计入取得和呈现验收。

054–057 的独立消费者在窗口上检查旧命令拒绝、提交后取消、错误完成点、连续呈现、
重配后重新取得以及末次绘制后直接关闭。浏览器另测跨事件资格失效，复制实际画布核对三角形内部与外部像素。
可控后端检查跨目标混用、重复提交、暂忙后重试和未提交命令阻止排空。
[Vulkan 退休测试](../../tests/backends/vulkan/retirement.cpp)用可控分派表驱动生产代码，
覆盖 KHR 与 EXT 归还、重复取得、逐图像呈现 Fence、末帧排空、目标失效与等待故障。
[生命周期测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证退休尚未结束时，设备丢失立即
通知设备和实例，其他使用继续阻止释放。复现命令见[构建指南](../guides/build.md#验证无窗口设备)。
本机 Intel UHD Graphics 630 未报告交换链 maintenance1，Windows 实机只覆盖基础路径。
[设备选择测试](../../tests/backends/vulkan/retirement.cpp)用可控分派表执行生产代码的
设备扩展枚举、特性查询、逻辑设备创建参数组装和取消归还。枚举 KHR、EXT 两种表面支持、
两种设备扩展和特性位的 32 种组合，逐组检查缺少基础交换链时拒绝、同族配对、KHR 优先、
特性未开启时只启用基础交换链，以及归还所调用的实际分派入口。表面支持由测试输入给出，
未经过真实实例扩展协商。Windows Intel UHD 630 上单独打开[退休日志](../guides/ci.md#桌面安装消费者)，
双窗查看器报告三次呈现队列空闲，关闭日志重建后双窗仍通过。

058–059 已接入[帧上下文和租约](../design/gpu/presentation-api.md#058059-帧上下文与租约)。
独立消费者用同一租约创建两个录制器，回收后再用该槽绘制窗口。
可控后端覆盖双窗口快慢提交、未提交命令、延迟映射、队列容量不足后的重试、
局部关闭和设备丢失。按 GFP29 另测两个视图共享一个槽，结束租约后保留第三个未提交的 CPU 录制器。
分别先归还录制器、先结束慢提交，确认另一方仍可阻止复用。两者解除后复用同一槽，
检查代次已改变。Windows Clang Debug 单元测试 8 项通过。此处只验证录制器借用，
不涉及独立的帧临时缓冲区接口。

060–062 的[复现入口](../guides/build.md#验证无窗口设备)覆盖 Windows 原生窗口、可选 SDL3
窗口和浏览器双 Canvas。两个交换链共用设备，左侧呈现后用零尺寸暂停，右侧仍可呈现。
左侧关闭排空后由宿主销毁原生窗口，右侧继续重配、绘制并直接退出。Web 另测替换左侧
Canvas 后拒绝旧引用。SDL3 消费者检查实例未声明来源时创建失败，换用正确实例后可复用窗口。
可控后端延迟左侧退休，按轮核对推进次数，分别在提交前后恢复右侧操作，提交与呈现各一次。

### 063 跨平台呈现与关闭

按[验证矩阵](../design/diagnostics-testing.md)复核本节的独立宿主、双目标、分路径退休、
CPU 录制借用和停止普通帧后的排空。Windows 原生 Vulkan 基础路径见上文。
[Linux 桌面作业](https://github.com/synchronized/granit/actions/runs/49843498881) 的
`33f0387c` 使用 Lavapipe，核心 10 项、查看器 5 项、ImGui 消费者 3 项通过。
按[退休日志](../guides/ci.md#桌面安装消费者)，Wayland 记录 1 次 EXT 图像归还和
4 次呈现 Fence 完成，XCB 分别为 2 次和 8 次。两者均通过末帧后直接关闭。
这些次数是本次观察值，不能作为驱动选择图像数量的固定要求。

Chrome WebGPU 使用 Emscripten Release 父工程消费者的
[`lifecycle.html?surfaces`](../../tests/backends/common/lifecycle.html)。
真实队列完成后测试页保留通知，库暂停推进，独立定时器报告 `window-host-event`。
恢复推进后确认右侧交换链未提前排空，再交付通知，依次得到 `surface-pair-ok`
与 `gpu-live-ok`。页面还验证末帧 Canvas 像素，并拒绝同队列追加提交。

063 的上述路径通过。EXT 使用实际软件驱动，KHR 归还和等待错误另由可控分派验证。
未在硬件驱动上验证增强路径。设备丢失仅有注入证据，未复现真实硬件故障。

## M4 传输、着色器和管线服务 · GMT/GBP/GSH/GSL/GDT

070–072 已接入[内存意图、预算与上传暂存池](../design/gpu/transfer-api.md)。
[独立消费者](../../tests/backends/common/lifecycle.cpp)检查偏好与硬要求、跨设备查询、
独立大块上传后立即覆盖源、读回末尾字节、零预算下普通提交和在途统计。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖共享资源去重、乱序归还、空闲切片复用、
整页释放和预算拒绝。

073–075 已接入[批量上传、纹理布局和映射租约](../design/gpu/transfer-api.md)。
独立消费者在第 1 层第 1 级上传带填充的 3×2 纹理，覆盖右下角并逐字节回读。
Vulkan 另测映射写入、GPU 复制、冲突拒绝与映射读取。WebGPU 验证硬要求失败和复制路径。
可控测试覆盖取消、放弃写、刷新失败、设备丢失和关闭等待。直接映射目前仅有 Vulkan 实现。

076–078 已接入[异步回读与流式接纳](../design/gpu/transfer-api.md#076078-回读接纳和多级上传)。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)在映射期间放弃回读、单独保留提交观察者，
并用 1、2、4 个提交槽反复验证容量拒绝、乱序回收和普通提交。
[独立消费者](../../tests/backends/common/lifecycle.cpp)使用 6×4、3×2、1×1 三级纹理，
核对边缘覆盖、跨层未初始化读取、提交重试及设备排空后的字节。
首版只支持未压缩颜色格式，多次局部写不能替代首次完整初始化。

079–080 已接入[等价布局与独立所有权](../design/gpu/binding-pipeline.md#等价布局与独立所有权)。
[设备内索引](../../src/gpu/pipeline/pipeline_cache.h)使用 Caors 哈希表，按规范化内容查找弱引用。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)强制哈希碰撞，逐字段核对组布局和组序，
并覆盖在途取消、失败重建、跨设备隔离和清理。
[独立消费者](../../tests/backends/common/lifecycle.cpp)用两份顺序不同的等价描述分别创建绑定组和
管线布局，释放布局所有者后继续绘制并回读。

081 已接入[动态偏移与小常量](../design/gpu/binding-pipeline.md#动态偏移与小常量)。
绘制和分派按设备对齐与实际绑定范围校验偏移。独立消费者用同一组切换两份颜色常量，
补写缺失区间后重试，并回读非零偏移的 Storage 计算结果。

082–083 已接入[设备内管线复用与在途合并](../design/gpu/binding-pipeline.md#同一设备的管线请求)。
可控测试统计后端创建次数，覆盖代码碰撞、独立取消、失败重试和关闭排空。
独立消费者分别释放重复请求得到的计算和图形管线，继续用另一份身份分派、绘制和回读。

084–085 已接入[驱动缓存与预热](../design/gpu/binding-pipeline.md#驱动缓存与预热)。
[Vulkan 快照](../../src/gpu/backends/vulkan/driver_cache.cpp)核对封装、设备、驱动与负载，
无显式缓存的后端保留普通创建。预热沿用管线请求与独立所有者，按设备限制未交付项。
可控测试覆盖额度、取消与失败重试，独立消费者分别释放和持有预热结果。

086–087 已接入[离线制品与模块复用](../design/rendering/shader.md#086087-离线制品与模块复用)。
[公共入口](../../include/granit/gpu/shader_library.h)支持无设备加载、按目标查找和独立反射。
可控测试覆盖输入释放、非法布局、候选失败、设备隔离与模块复用。独立消费者以固定
反射样本检查布局并执行计算回读。同源编译验证见下文。

088–090 已接入[宿主编译与定义](../design/rendering/shader.md#宿主编译与定义)。
[测试](../../tests/shader_tools/host.cpp)验证 Include 依赖、定位诊断与定义引用。
[双目标复验](../../tests/shader_tools/portable.py)重新生成制品、比对物理接口及交付样例，
独立消费者运行同源绘制、无绑定计算与运行时 Storage 数组分派，回读核对有效范围和边界。

### 094 便携路径复验

运行库与工具基线为 `096fd2e1`。按[宿主工具指南](../guides/build.md#宿主着色器工具)
使用 Windows Clang Debug、Caors 0.15.0、锁定工具包 v20260720.160313。
宿主源码构建、安装工具读取迁移后的 Windows SDK、安装工具读取 Web SDK 三组均通过
`granit.shader.host` 和 `granit.shader.portable`。显式给出缺失的输入目录时编译失败。
比较对象为同源 HLSL 生成的 SPIR-V、WGSL、反射布局和 `examples/common/portable.h`。
运行时消费者使用与生成结果逐字节相符的样例，未验证任意外部资产包的热加载。

- [可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)覆盖暂存页整体计费、切片复用与整页释放、
  容量不足时的普通提交、取消回读、布局及管线键碰撞、预热和重试。
- [安装消费者](../../tests/backends/common/lifecycle.cpp)核对多级纹理、非零偏移绑定、实际回读，
  等待在途计数归零后检查暂存页仍可复用、回读分配已释放。Windows Vulkan 通过驱动缓存
  导出与跨设备检查。WebGPU 报告无驱动缓存，普通创建和绘制继续通过。
- Emscripten 5.0.6 Release 静态安装消费者在 Node 通过 3 项基础测试。
  Chrome 158.0.8127.108 另以 WebGPU 运行基础、双 Canvas、缓冲区错误、启动退出及两种
  丢失注入顺序，六组均到达 `gpu-live-ok`。双 Canvas 检查窗口三角形像素，
  丢失由测试页注入。运行方法见[设备验证](../guides/build.md#验证无窗口设备)。

此结论限于 070–090 的当前便携范围。直接映射仅在 Vulkan 验证，WebGPU 走复制路径。
091–093 仍为可选。Linux 和最终交付候选版本另由 211–213 核对。

## M5 渲染图 · GRG

100–102 已接入[图定义、逻辑版本与导入预检](../design/rendering/render-graph.md#100102-从导入资源开始)。
[定义测试](../../tests/unit/render_graph/definition_test.cpp)覆盖旧读、冲突写、跨图和失败后修正。
[独立消费者](../../tests/backends/common/lifecycle.cpp)用真实资源检查槽位重绑、别名、描述和失效。
预检检查资源身份与描述，实际内容和录制寿命见下方执行验证。

103–110 已接入[临时资源与计划](../design/rendering/render-graph.md#103110-临时资源与计划)。
[编译测试](../../tests/unit/render_graph/compile_test.cpp)检查版本、范围、循环、稳定顺序、裁剪、
寿命和回调所有权。独立消费者从安装包及父工程调用计划检查和录制校验。

111–118 的[执行与复用](../design/rendering/render-graph.md#111117-执行与复用)覆盖串行单队列路径。
[独立消费者](../../tests/regression/rendering/graph_case.h)在 Vulkan 与浏览器上检查未初始化拒绝、
补写重试、重绑回读、过期引用、单级单层附件和禁止重放。
[可控测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)验证设备预算不足时释放部分分配、
在途不复用及退休后复用。094 同批桌面与浏览器安装消费者均观察到 `graph-execution-ok`、
`geometry-retained-ok`、`material-publication-ok` 和 `forward-pixels-ok`。
绘制覆盖标准场景及后处理。118 的模拟测试让同一计划先接纳一批，再返回接纳不明。
第二批不能重放，观察点仍指向第一批。关闭时分别提供安全证据，确认两批资源独立释放，
最终保留接纳不明故障。此项只验证故障处理，未在真实驱动制造接纳不明。
直接呈现的图输出目前只在 Windows 的 Viewer 验证。

### 115 与 118 图诊断复验

[编译测试](../../tests/unit/render_graph/compile_test.cpp)覆盖七种保留和裁剪原因。
[模拟测试](../../tests/unit/gpu/mock/lifecycle_test.cpp)对照跟踪开关，两组 GPU backing
均从 64 字节回落到零。另覆盖图预算不足、设备分配拒绝、在途与退休后复用、
跨设备重试和接纳不明。完成失败后原设备拒绝新工作，切换设备后重新分配，
诊断保留前批失败原因。故障由模拟后端注入。

[安装消费者](../../tests/regression/rendering/graph_case.h)在 Windows Vulkan 与 Chrome WebGPU
检查导入重绑、预算拒绝、放弃和复用，输出 `graph-decisions-ok`。
同一清除计划分别关闭、开启跟踪，4 × 2 纹理回读均为 32 个零字节。
此处只核对声明资源与 GPU 占用，未测量诊断数组的 CPU 内存开销。
