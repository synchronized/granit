<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 诊断与验收矩阵

[目标设计](README.md) · GDT。以下为重建契约，具体签名和实现以各任务验收为准。

## 诊断与计时

- GDT01：通用 Logger 复用 Caors CDL01–80
- GDT02：通用 CPU Trace 优先复用 Caors
- GDT03：Granit 负责 GPU 专有诊断
- GDT04：Gneiss 负责 Editor 诊断展示
- GDT05：Logger、Trace、Metrics、Fault Report 分离
- GDT06：不建立巨型 Diagnostics Manager
- GDT07：Backend Diagnostic 转换为结构化日志
- GDT08：退役重复通用日志分发设施
- GDT09：GPU Timestamp Query 与高层 Profiler 分离
- GDT10：GPU Profiling 为可选 Device 能力
- GDT11：不强制模拟 Vulkan Timestamp Stage
- GDT12：Timestamp 不可用不阻止普通渲染

## 203 从关闭快照生成故障报告

宿主按设备或实例保存 `close_status()` 快照，依据 `first_fault()`、`device_lost()`
和 `drained()` 决定是否继续推进。实例的首错和后续丢失可能来自不同设备。
报告只用于展示。应用需要关联设备时应同时记录自己的设备标识。

```cpp
const auto status = device.close_status();
if (status.first_fault() != gpu::close_fault::none) {
  char storage[128];
  auto text = status.format_fault(storage);
  if (!text.empty())
    display(text);  // 宿主同步读取，异步保存需复制。
}
// 照常推进实例直到排空，报告生成或展示失败不改变关闭责任。
```

无首错或容量不足时返回空视图，缓冲区保持原样。文本不带终止符，
包含首错、Caors 错误码、丢失事实、阻塞原因和排空状态。无需日志、设备句柄或堆分配。
快照不会随推进变化，读取新事实须重新取值。文本格式不作为机器解析协议。

## 追踪与故障

- GDT13：不使用 CPU 耗时伪装 GPU 耗时
- GDT14：GPU Profiling 结果异步发布
- GDT15：Profiling 不默认阻塞普通 Frame
- GDT16：Query Range 复用遵守实际执行寿命
- GDT17：Query Pool 不强制绑定 Presentation Frame
- GDT18：Profiling 容量不足时允许跳过采样
- GDT19：CPU 与 GPU Clock Domain 明确区分
- GDT20：通过执行身份关联 CPU/GPU Trace
- GDT21：Clock Calibration 作为可选能力
- GDT22：使用动态 Profiling Scope Identity
- GDT23：退役固定 Pipeline Stage Metrics
- GDT24：提供结构化 Resource Metrics
- GDT25：公开身份与内部资源数量分离
- GDT26：逻辑大小、估算大小、实际分配分离
- GDT27：不可用指标明确标记 Unknown
- GDT28：Metrics 不重复计算重叠内存分类

## 验收与性能

- GDT29：Resource Inspector 采用显式诊断操作
- GDT30：Inspection Snapshot 不长期保活 GPU Resource
- GDT31：Inspection 具有独立容量预算
- GDT32：支持资源保活关系诊断
- GDT33：Render Graph Inspector 消费实际编译结果
- GDT34：支持 Pass Culling 与 Allocation 原因诊断
- GDT35：Contract Validation 与 Extended Validation 分离
- GDT36：Release 保留必要合法性检查
- GDT37：Backend Validation 不替代公共契约
- GDT38：Device Lost 通过可靠状态传递
- GDT39：Fault Report 独立于普通 Logger
- GDT40：报告生成失败不破坏故障处理
- GDT41：支持 Resource Name 与 Command Debug Marker
- GDT42：外部 GPU Capture 为可选 Integration
- GDT43：支持确定性 Fault Injection
- GDT44：Mock Backend 用于生命周期契约验收
- GDT45：Mock Backend 不替代真实 GPU 测试
- GDT46：建立分层测试体系
- GDT47：Portable Contract 在多个 Backend 验收
- GDT48：Image Regression 具有明确容差策略
- GDT49：Skipped 不等于 Passed
- GDT50：建立独立模块 Benchmark
- GDT51：不提前冻结缺乏测量依据的性能指标
- GDT52：Diagnostics 不默认改变正常渲染同步行为

## 实施摘要

[内部错误记录](../../src/gpu/diagnostics/diagnostics.h)保存失败原因、设备代和代内操作号。
操作号在调用后端前分配，拒绝后重试使用新号，不依赖已接纳的提交序号。
[模拟后端](../../tests/unit/gpu/mock/mock_backend.h)先保存业务结果，再尝试向 Caors 写入 `granit.gpu` 日志。`source` 标识失败原因，
`context.trace` 和 `context.span` 分别复制设备代和操作号。日志不持有资源，
丢弃计数只用于诊断。此适配不代表生产后端会写入 Caors 日志。模拟验证范围见[验收记录](../records/acceptance.md#007-诊断验证)。

Query pool 与高层 scope 分离。录制、接纳、GPU 完成、resolve/readback ready、sample publication 分离。未提交引用、GPU 写入/resolve、必要读取结束前不复用范围。容量不足跳过采样。样本关联 device epoch、queue、serial、execution、scope。未校准时钟不直接比较。Inspector 返回有界拥有型元数据，不长期保活 GPU 对象。依赖及裁剪原因来自实际 compiler/registry。Fault 状态发布不依赖报告分配或日志成功。
T0 CPU、T1 Mock、T2 实际 backend、T3 图像回归（容差）、T4 性能/压力。首批目标为 Windows/Linux Vulkan 和 Emscripten 浏览器 WebGPU。无窗口 GPU 测试与无渲染 Headless 测试分别记录。其他平台不在本轮验收范围。区分通过、失败、不支持、未执行。Benchmark 覆盖资源、录制、提交、退休、传输、graph、material、scene、visibility、pipeline、diagnostics。无实测指标。
时间戳、帧追踪与 CI 需要在目标实现上重新验证。

## 后端与着色器验收矩阵

按[PLT07 构建矩阵](build-platform.md)选择配置。以下为验收方案，执行结果见[分阶段验收记录](../records/acceptance.md)。任务号省略 GRANIT 前缀。

| 任务 | 正向验证 | 反例与证据 |
|---|---|---|
| 002、004、211–213 | 分别构建并安装 Native Vulkan、Emscripten 浏览器 WebGPU。检查独立消费者的头文件、导出 Target、传递链接和制品清单。 | 配置 Native + WebGPU 或 Emscripten + Vulkan 应被拒绝。未选择的生产后端不得进入依赖闭包。单独验证 CPU/Mock 和 Gneiss 无渲染边界。 |
| 023–024、061 | 分开验证 Vulkan 队列与浏览器 WebGPU 回调、Canvas 和停止普通帧后的推进。 | 故意缺少必需能力，验证明确失败。禁用浏览器 WebGPU 不得转用 Mock 或另一 API。Node 结果不得计作浏览器运行。 |
| 033–038、046–048 | 不链接高级工具与服务，加载 SPIR-V 或 WGSL 样例，显式创建布局、执行绘制、计算及回读。 | 错误格式、入口或布局不发布可用结果。提交、异步校验和像素结果分别记录。按已声明能力报告缺测。 |
| 079–085 | 重复描述、并发请求和预热共用创建路径，核验创建次数、独立 Owner 和回收。 | 改变代码但保留接口、改变采样数、强制哈希冲突、切换设备代等均不得误复用。无驱动缓存接口时验证普通创建。 |
| 086–090、094 | 同一逻辑样例产出两种目标，核对反射、实际布局与已知输出。使用 Native Vulkan 与真实浏览器分别运行。 | 混用目标、偏移错误或超出设备限制时给出具体诊断。离线校验和浏览器实际运行分别留证。 |
| 100–118 | 复用计划并更换兼容导入，核验声明、实际访问、裁剪及读回。 | 注入导入槽别名、未初始化 mip、过期 acquisition 和部分接纳。安全拒绝或重建计划，已接纳记录继续保活。 |

## 生命周期验收矩阵

004 的[提交契约测试](../../tests/unit/gpu/core/submission_test.cpp)已覆盖命令消费与保活计数。[模拟队列](../../tests/unit/gpu/mock/mock_backend_test.cpp)和[故障注入](../../tests/unit/gpu/mock/fault_test.cpp)
覆盖部分 T1 场景，范围见[实施清单](../plans/implementation.md)。下列场景仍需端到端验证。数字沿用 GRANIT 任务后缀。按[录制与状态](gpu/command-recording.md)、[提交与退休](gpu/submission-retirement.md)、[取得与呈现](gpu/frame-presentation.md)与[宿主推进](integration/window-platform.md)检查，不另建任务或公共追踪接口。

| 任务 | 复现场景 | 判定与最低证据 |
|---|---|---|
| 004–007、040、043 | 本地拒绝、原生明确未入队、已消费后报错、接纳不明各一次 | T1 对照命令有效性、已接纳范围、候选状态与回收计数。未入队且命令可用才允许重试。报告分配失败不改变归属。 |
| 013–015 | 发起后立即退出，分别在 Adapter 等待、设备成功未取、已取走后取消。补测登记内回调、重复取消与丢弃请求 | T1 核对取值前取消不交付，取值后取消不撤销。未交付对象只清理一次。丢弃请求后仍能推进。 |
| 013–015、022 | 部分创建失败后重试，旧请求回调迟到。设备分别在移交前后丢失 | T1 检查初始错误不被取消覆盖，旧代不污染新代。交付前失败不发布 Device，交付后通过设备状态可见。 |
| 021–025 | 同实例两个设备，仅关闭其一，再整体退出。故意暂扣借用、延迟回调、停止绘制、重复请求关闭 | T1 分别核对局部与整体排空，先报错后清理，归还前可识别阻塞原因。T2 记录实际可支持范围，单设备运行不能证明多设备隔离。 |
| 023–025 | 无窗口启动中退出、丢弃请求后无帧推进，随后销毁宿主设施 | T2 分列 Vulkan 和真实浏览器。记录最后一次外部访问、最后一轮推进和事件源撤销的顺序。浏览器插入无关宿主事件，禁止用超时或页面退出判定成功。 |
| 013–015 | 在已关闭实例发起请求、对空请求和已取走请求分别取值 | 比较公开错误的类别、数值与阶段，验证调用方能区分关闭与请求误用。 |
| 014–015 | 同一个 Adapter 两次请求相同且可满足的限制。对照从同一开放 Instance 重新发起默认请求 | 分别记录本地拒绝、后端失败和成功。不以第一次超限被拒绝代替两次合法请求。 |
| 017 | A2 单项先成功，B1 独立完成，A1 分别晚成功和晚失败。另测跨代、耗尽和拒绝 | T1 对照单项终态与连续前缀。跨域查询报错。失败阻断时须能退出等待。耗尽在调用后端前拒绝。 |
| 018–020 | 保留 UI 观察副本，丢弃另一个。分别让终态与使用结束证据先到 | T1 检查执行依赖、暂存空间、回调和物理分配分别解除。结果可重复读，预算在实际销毁后才归还。 |
| 019、021–024 | 对已交付设备注入非正常丢失，交换下一轮推进和关闭请求的顺序 | 两种顺序均须保留设备及实例故障直至排空后。主动销毁单独对照。桥接注入不计为真实驱动故障。 |
| 017–020、025 | 两队列共用一资源。打乱回调并撤回观察者 | T1 验证未覆盖的前缀不跳号、不同代不串用、最后一个使用者结束后只释放一次。T2 在实际支持配置验证同步覆盖范围。 |
| 021–024 | 停止普通帧后延迟通知。注入设备丢失和回调登记失败 | T1 记录故障通知和释放为不同事件。T2 每个声明后端分别证明无普通帧可推进，无法实际触发的故障注明模拟范围。 |
| 039–043 | 并行反序提交，A 接纳、B 拒绝或不明、C 未调用 | T1 对比逐资源状态与依赖结果，不能重放 A。T2 浏览器验证设备侧校验错误，不能把队列进度当成功。 |
| 044–048、076 | 延迟回读或映射，取消一个观察者，另一次执行正常完成 | T2 核验已知计算输出、映射与预算。T3 比对离屏三角形像素。无效读回不能交付旧数据。 |
| 054–057、062–063 | 双目标中一个在提交前取消、提交后取消或 Present 报错。旧代不再 Acquire，最后关闭两个目标 | T1 验证各清理责任只转移一次。T2 Vulkan 分别记录扩展启用和缺失时的同步、归还与最后一代销毁依据，不能用新帧掩盖挂起。 |
| 058–059 | 延迟其中一个 View 的提交，同时释放 Frame Lease 并保留一个 CPU 借用 | T1 分别解除两种占用，任一种尚在时不得复用对应 Slot。重新取得须有新身份。 |
| 024、061、063 | 浏览器 Canvas 重配、旧纹理过期、末帧之后请求关闭 | T2 真实浏览器记录普通帧计数停止、每轮返回事件循环、延迟通知和释放顺序。插入独立宿主事件验证可调度。先暂停再恢复推进，不能把暂停判为成功。 |

每组记录固定修订、后端与绑定版本、设备能力、输入序列、接纳结果、设备与队列代、图像代、实际释放依据和残留对象。适用时记录宿主推进耗时与超时原因。按现有 EVD 集中留证，T1 不替代 T2，Node 不替代浏览器，缺测单列。

## 200–201 资源与保活路径

宿主线程可从有效资源、未提交命令或已接纳的队列完成点查询。同一次查询仅借用调用方
提供的输出空间，无额外 GPU 工作，不轮询也不等待。以下三种入口分别用于相应阶段，
命令提交后改用回执中的完成点。

```cpp
std::array<granit::gpu::resource_info, 64> rows{};
auto before = device.inspect(texture.ref(), rows);
auto recorded = commands.inspect(rows);
auto receipt = queue.submit(commands);
if (receipt.observer) {
  auto live = queue.inspect(receipt.observer->point(), rows);
  if (live.ok()) {
    auto path = std::span(rows).first(live.value().written);
    // 消费 path，truncated 为真时可用更大数组重查。
  }
}
```

- 每次只覆盖 `written` 个元素，容量为零也可探测是否有输出。`truncated` 表示还有未复制的路径，
  不承诺跨查询状态不变。失败时忽略整个输出。需要保留历史时复制有效元素。
- 按持有方向深度优先展开。`retained_by` 指向本次输出中直接持有者的行号，根行为空。
  视图指向父纹理，绑定组指向布局与实际绑定，绘制还包括顶点流、索引和附件。
  同一记录经多条路径出现时 `id` 相同，统计预算前须按该编号去重。
- `id` 仅在当前运行库内关联记录，不能转回句柄。`public_ids` 统计该记录仍在表内的身份，
  缓存复用时可大于一，公开身份全部撤销后仍可能由命令保活。字节字段只计该记录的
  资源预算，不含暂存池、回读池或未计费的驱动内存。
- 失效或异设备资源、空命令、异队列完成点均失败。队列仍存在时，已退休的提交返回空结果。
  提交结果可先于退休发布。诊断数据不拥有资源，不能作为释放、同步或可访问性的依据。
  入口只追踪选定根的依赖，未提供全设备枚举或从资源反查所有持有者。

## 204 命令调试标记

调用方在录制点使用 `command_encoder::insert_debug_marker(std::string_view)`。
通道外、渲染通道和计算通道都可调用。标签须为 1–255 字节的 UTF-8，禁止内嵌 NUL。
调用返回后可立即释放原文。无效输入返回 `invalid_argument`，不改变录制状态。
已停止的录制器返回 `cancelled`，已消耗或通道录制失败的录制器拒绝写入。

标记不产生资源访问、同步或额外提交。只有标记的录制器仍不能完成命令。
Vulkan 在实例支持时启用 `VK_EXT_debug_utils`，缺少扩展或入口时忽略合法标记。
WebGPU 按当前通道选择相应的编码器。成功只表示调用被接纳，外部工具捕获和显示属于可选集成。

## GPU 性能分析专题 v0.1.2

目标契约基于 v0.269 的 GDT09–23。专题将 092、093 纳入必需范围。
使用方法见[宿主指南](../guides/gpu-profiling.md)。以下为调用方设计。

```cpp
auto id = device.start_profiling();
if (id.ok()) {
  {
    auto scope = encoder.debug_scope("Shadow");
    // 在这个作用域内录制并结束完整的物理通道。
  }
  // 结束录制，沿用原队列提交或合法放弃。停止后仍可收到晚到结果。
  auto stopped = device.stop_profiling(id.value());
  std::vector<granit::gpu::profile_sample> samples(256);
  auto batch = device.collect_profiles(samples);
  // 只消费前 batch.count 条，后续宿主轮次继续推进并收集。
}
```

- 设备协调线程控制采集和唯一消费端。只允许一个活动采集，停止校验设备和采集代，
  不等待 GPU。并行录制在接纳时冻结代次，在途数和结果交付在同一锁下结算。
  仅在停止、录制交接完成且在途与就绪均为零时排空，完整性还需独立核对身份和损失。
- 录制器独占。区间不能移动、复制或跨线程。外层区间能包围完整通道，通道内区间
  必须先结束。瞬时标记不计时。关闭原生标签仍允许保留采样名称。
- 物理通道独立采集。图提供执行关联，合并只记一次，裁剪不计时。浏览器在申请设备时
  协商时间戳，仅按支持位置计时。无能力时继续录制，缺样不补零。
- 样本拥有文本和身份，不持有资源。先验证同一时钟域与计数器回绕，再换算纳秒。
  未提交放弃、接纳不明和设备丢失不得产生有效耗时。已提交查询由原退休路径保活。
- CPU 区间经 Caors 私有接入。完成样本由宿主发布耗时曲线，曲线的横轴为发布时间。
  原生 GPU 时间线须独立实测 P1–P4 并另获批准。无主动抓帧 SDK、公开查询池或多订阅。

## 诊断协作

CPU Trace 与 Metrics 继承 [Granit 接入](caors-integration.md)。

## M6–M8 验收矩阵

对应[材质发布](rendering/material.md)、[场景同步与快照](rendering/render-scene.md)、[管线与视图](rendering/render-pipeline.md)与[驻留与反馈](integration/streaming.md)。编号沿用 GRANIT 后缀。M8 使用独立调用方模拟资产版本与需求，不引入 Gneiss。真实 World 和 AssetManager 的联调由 Gneiss 负责。

| 原任务 | 注入的顺序或条件 | 必须观察的结果 |
|---|---|---|
| 123–130、148 | 旧命令在途，参数 9 先于 8 完成。再令布局不兼容 | 旧参数字节不被覆盖，8 不回写，禁止新旧布局混用。记录候选、实际绑定和最终释放。 |
| 131–135、182 | 增量已应用后故意占满快照槽，再释放一个槽 | 发布可重试，结构操作只应用一次。另测半应用失效、新 Epoch 恢复及旧包迟到。 |
| 136–147、170 | 两个相机和不同刷新率，调试 View 暂停后关闭，拾取结果晚到 | 一次提取可服务两端，各自剔除和更新历史。共享分配计一次，过期拾取不命中新对象。 |
| 130、144–146、172–174 | 两个等待者请求相同键，撤回一个。另一次改变采样数并延迟创建 | 兼容请求只创建一次。不同键不误合并。普通帧继续。跳过可选 Draw 与缺失必需输出分别验收。 |
| 150–157、163–167、174、183 | 分别执行 Unlit、Forward PBR、独立 Canvas 和自定义 Feature | 无 PBR 的路径独立运行。标准路径验证阴影、曝光与输出变换，不重复应用 gamma。必要输入缺失时不得发布无效输出。 |
| 180–184 | mip 2 早于 3 完成，旧反馈晚于 View 关闭。Mesh 只驻留非连续 LOD | 纹理范围不跨空洞，移除单源需求不影响其他来源。只绘制合法 LOD。无合法选择时按策略处理。 |
| 122、128、184–185 | 100 MiB 硬上限，已用 72 MiB，新表示需 40 MiB，旧表示仍被引用 | 拒绝超限接纳或延期。记录逻辑驱逐与物理回收的不同时间、峰值及重试结果。 |
| 134–136、180–185 | 已接纳上传后撤销需求、设备丢失、停止帧，再交付旧回调 | 无旧代发布、无提前回收、必要清理独立推进。分别验证安全退出及在宿主能创建新设备时的代次隔离。 |

T0/T1 验证顺序与状态，T2 在 Native Vulkan 和真实浏览器 WebGPU 核对资源使用与完成，T3 记录颜色、深度或拾取的期望和容差。T4 复用 208–210：记录提取和复制次数、共享与独占字节、快照持有时间、每 View 准备与绘制次数、实际 Pipeline 创建耗时、上传与退休峰值。固定输入和设备配置，不能从设计推断性能已达标。

## 下游需求的独立验证

在 Granit 内构造独立调用方，覆盖以下消费条件。真实 Gneiss 联调属于下游项目。
世界状态与 GPU 对象分开，宿主提取并绑定数据，Granit 保留场景与设备资源。
可靠的场景同步不能因某个视图跳帧而丢失。双视图共享设备和快照，分别关闭各自的 Surface。

| 能力 | 调用方验收 |
|---|---|
| GPU Submission Completion | 区分 CPU 提交与 GPU 实际完成，明确队列、线程、设备丢失及关闭行为 |
| Resource Retirement | 最后 GPU 使用结束后安全回收，旧版本与 staging 生命周期独立，关闭 drain |
| Texture Mip Upload | 部分上传、合法连续可见 mip 范围、完成后发布。首版不要求 sparse |
| Mesh Upload | 独立 LOD 资源、候选构建与版本切换、旧资源保活 |
| Staging Ownership | 异步上传持有真实 backing。预算直到实际完成归还。检查 Caors buffer 接入价值，不强制引入依赖 |
| Domain Publication | 检查候选资源隔离、绑定切换、线程权限与失败边界。不假设无失败 commit |
| Native/Web | 分别运行 Native Vulkan 与 Emscripten 浏览器 WebGPU 的上传、完成、取消和关闭测试。固定配置待源码核验 |
