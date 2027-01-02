<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 渲染图

[目标设计](../README.md) · GRG。以下为重建契约，具体签名和实现以各任务验收为准。

## 100–102 从导入资源开始

从 `Granit` 包链接静态目标 `granit::render_graph`，它公开依赖 `granit::gpu`。
下例在设备线程启动一次 256 字节的离屏复制和回读。宿主传入两个不同的缓冲区，
源数据须在提交前完成初始化。返回的 `execution` 由宿主跨事件持有。
在 [独立消费者](../../../tests/regression/rendering/graph_case.h) 中还可看到中间临时资源与多批次复用。

```cpp
#include <granit/render_graph/graph.h>

namespace rg = granit::render_graph;
namespace gpu = granit::gpu;

caors::result<rg::execution, rg::issue>
start_copy(const gpu::device& device, gpu::buffer_ref from, gpu::buffer_ref to) {
  rg::builder b;
  auto src = b.import_buffer("src", 256, gpu::buffer_usage::copy_src);
  if (src.failed()) return caors::unexpected{src.error()};
  auto usage = gpu::buffer_usage::copy_dst | gpu::buffer_usage::copy_src;
  auto dst = b.import_buffer("dst", 256, usage);
  if (dst.failed()) return caors::unexpected{dst.error()};

  auto copy = b.add_pass("copy");
  if (copy.failed()) return caors::unexpected{copy.error()};
  auto input = src.value().initial();
  if (auto r = b.read(copy.value(), input); r.failed()) return caors::unexpected{r.error()};
  auto out = b.write(copy.value(), dst.value().initial(), rg::write_mode::discard,
                     {}, rg::coverage::full);
  if (out.failed()) return caors::unexpected{out.error()};
  struct transfer { rg::version src, dst; };
  auto record = b.record(copy.value(), transfer{input, out.value()},
                         [](const transfer& data, rg::recorder& r) {
                           r.copy_buffer(data.src, {0, 256}, data.dst, 0);
                         });
  if (record.failed()) return caors::unexpected{record.error()};

  auto read = b.add_pass("download");
  if (read.failed()) return caors::unexpected{read.error()};
  if (auto r = b.read(read.value(), out.value()); r.failed()) return caors::unexpected{r.error()};
  if (auto r = b.side_effect(read.value()); r.failed()) return caors::unexpected{r.error()};
  auto download = b.record(read.value(), out.value(), [](const auto& v, rg::recorder& r) {
    r.read_buffer(v, {0, 256});
  });
  if (download.failed()) return caors::unexpected{download.error()};

  auto definition = std::move(b).finish();
  if (definition.failed()) return caors::unexpected{definition.error()};
  auto plan = definition.value().compile();
  if (plan.failed()) return caors::unexpected{plan.error()};
  rg::execution run(plan.value());
  rg::binding inputs[] = {{src.value(), from}, {dst.value(), to}};
  if (auto r = run.begin(device, inputs); r.failed()) return caors::unexpected{r.error()};
  return run;
}
```

这里以回读的 `side_effect` 保留依赖链。只需写入外部缓冲区时，可省略回读通道，
改用 `b.output(out.value())` 保留复制结果。`record` 回调使用 `write` 返回的新版本。

- builder 单线程构建，复制名字，槽和 Pass 分别要求非空、无内嵌零且名称唯一。
  每个 Pass 至少有一次访问。成功冻结后只读，旧 builder 拒绝继续使用。
  标识仅在所属定义中有效，不能借其他图中相同的位置访问资源。
- 槽的初始版本代表外部输入。写必须从当前末版派生，保留写需要旧内容，
  丢弃写不保证初始化。允许其他 Pass 读取旧版本，后续编译据此建立反依赖。
  同一 Pass 对同一资源只声明一次，读改写使用 preserve。注册顺序不决定执行顺序。
- 每次准备时传入完整绑定表，顺序任意。缓冲区至少满足字节数，纹理尺寸、层数、
  mip 和格式精确匹配，用途可为超集。拒绝缺失、重复、跨图、跨设备、过期及别名。
  检查仅在调用期借用，不能代替录制时重新解析和提交时的初始化校验。
  宿主保活动态导入资源至提交接纳或放弃本批。预检不录制或提交工作。
- 定义和导入校验错误通过 `caors::result<T, rg::issue>` 返回，失败不发布新版本。
  构建阶段的标准容器分配沿用宿主异常配置。下节介绍编译计划与录制校验。

## 103–110 临时资源与计划

另起一份构建器 `b`，令 `dst` 为已导入的目标槽。可先清零临时缓冲区，再复制到外部。为展示错误边界，
下例只在声明成功后冻结图，省略创建失败的处理。

```cpp
auto both = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst;
auto scratch = b.create_buffer("scratch", 256, both).value();
auto clear = b.add_pass("clear").value();
auto ready = b.write(clear, scratch, rg::write_mode::discard,
                     rg::buffer_range{0, 256}, rg::coverage::full).value();
if (b.record(clear, ready, [](const auto& v, rg::recorder& r) {
      r.clear_buffer(v, {0, 256});
    }).failed()) return;

struct copy_data { rg::version src, dst; };
auto copy = b.add_pass("copy").value();
if (b.read(copy, ready).failed()) return;
auto out = b.write(copy, dst.initial(), rg::write_mode::discard,
                   rg::buffer_range{0, 256}, rg::coverage::full).value();
if (b.record(copy, copy_data{ready, out}, [](const auto& d, rg::recorder& r) {
      r.copy_buffer(d.src, {0, 256}, d.dst, 0);
    }).failed()) return;
if (b.output(out).failed()) return;
auto plan = std::move(b).finish().value().compile().value();
```

- 临时资源初始无有效内容。缓冲区范围以字节计，纹理范围沿用 GPU 的 mip 和层约定。
  省略范围表示全部。只有显式声明完整覆盖才建立有效区间，丢弃写使原范围失效，
  范围外保留。保留写与读取要求输入覆盖整个声明范围。导入内容仍由实际提交校验。
- 每个 Pass 可登记一次录制函数，图拥有移动后的数据和函数，计划共享其寿命。
  数据按常量引用传入，外部借用及回调所在模块须保活。设备线程逐次串行录制，
  回调不得重入、保存录制器或自行提交。声明范围之外的访问导致整次录制失败。
- `output` 标记需要的末版，`side_effect` 保留有外部作用的 Pass。`after` 仅约束顺序。
  编译检查循环，按数据依赖保留生产者，独立节点按声明序稳定排序。
  计划记录顺序、裁剪、依赖和首次至末次使用。临时分配属于执行对象，固定导入纹理由图定义保活。
- `validate_recording()` 会实际调用保留的回调，验证清零、复制、回读或单层单级
  附件清除是否越界，检查完整写入承诺后丢弃指令。重复校验会重复调用回调。
  同一图的计划共享函数，重入或并发录制会失败。

## 111–117 执行与复用

执行对象绑定一份不可变计划，宿主保留对象和外部资源。在设备线程启动一次工作，
在后续事件循环中轮询准备并统一提交。回执中的观察者和回读按 GPU Core 契约使用。

下例接续 `start_copy`，由宿主在推进 `instance::poll()` 后调用。外层空值表示仍在等待。
一旦取得回执，先判断是否接纳，再观察完成和回读。不要在每次轮询时重建执行对象。

```cpp
std::optional<caors::result<gpu::submit_receipt, rg::issue>>
step_copy(rg::execution& run, const gpu::device& device) {
  auto ready = run.poll(device);
  if (ready.failed()) return caors::result<gpu::submit_receipt, rg::issue>{
      caors::unexpected{ready.error()}};
  if (!ready.value()) return std::nullopt;
  return run.submit(device);
}
```

| 调用方观察到的结果 | 下一步 |
|---|---|
| 外层为空 | 保留执行对象和缓冲区，返回事件循环。 |
| 图错误 | 记录 `rg::issue`。检查资源和调用顺序，放弃本批可调用 `reset()`。 |
| `rejected_reusable` | 保留同一批。容量不足先推进实例，未初始化读先补交上传，修复后重试 `submit`。 |
| `rejected_consumed` | 原命令已被消费，不能重试原批。排查原因后决定是否重新准备。 |
| `indeterminate` | 禁止重放，进入设备故障处理，继续推进清理。 |
| `accepted` | 停止调用 `step_copy`。保留 `observer` 与 `download`，分别轮询 `status()`。仅成功回读后使用字节。 |

- `begin` 复制借用标识，检查完整绑定、预估临时资源逻辑字节并录制符号操作。
  预算覆盖计划中实际保留的临时资源，实际分配仍受设备预算限制。无保留操作不提交。
- `poll` 不推进实例，不阻塞。它收取分配和视图请求，重查外部资源，
  用同一 GPU Encoder 生成命令。提交前失败丢弃本次准备，可重新开始。
- `submit` 使用启动设备的默认队列，再次核验借用。仅 `rejected_reusable`
  保留待提交命令，允许修复后重试。接纳或接纳不明后不能重放。提交后的失败由观察者报告。
- 每帧重新建图时，调用 `run.replace_plan(std::move(next))` 后再 `begin`。替换会放弃
  未提交的准备并清空分配诊断。仅在上次提交成功完成且设备相同时，按声明位置、名称和
  完整描述逐项复用仍需使用的临时资源。新增或上轮被裁剪的资源重新分配。
  仅引用临时纹理的附件还要匹配操作、实际纹理身份、视图范围和有效布局。
  全屏常量每帧重新写入，导入绑定和交换链图像每批重新提供。
- `reset()` 放弃未提交工作和池内所有者，不能撤销已提交工作。池内字节仍占用设备预算。
  池化不继承上轮逻辑初始化状态。宿主关闭前释放执行对象或调用 `reset()`。
- 首批录制支持缓冲区清零、复制和回读，以及单层单级颜色附件清除和回读。
  持久输出写入导入资源。当前不提供临时资源所有权移交或任意原生录制入口。

## 115 从调用方解释图执行

```cpp
// plan 为编译成功的计划。show_pass 与 show_resource 由宿主提供。
for (const auto& pass : plan.pass_decisions())
  show_pass(pass.name, pass.reason);
rg::execution run(plan, rg::allocation_tracking::enabled);
auto started = run.begin(device, imports, budget);
for (const auto& item : run.allocations())
  show_resource(item.name, item.status, item.reuse);
// 启动成功后仍按原协议推进、poll 和提交。每次 poll 后重新查询，包括失败时。
```

| 场景 | 预期 |
|---|---|
| 写最终输出、显式副作用、两者兼有 | 分别标明根原因。其他活通道由数据依赖保留 |
| 没有使用者、只有顺序边、数据使用者均被裁剪 | 分别标为 unused、ordering_only、consumers_culled |
| 不在最终调度中的资源、实际使用的导入 | unused、imported，不为它们请求临时分配 |
| 前批仍在途、设备变化 | 本批重新请求，记录无法复用的原因 |
| 前批完成失败 | 原设备停止接纳，切换设备后优先报告 previous_failed |
| 同设备前批成功且该项匹配 | reused，复用数量与 reused() 一致 |
| 图预算不足 | 超限资源记录需要量与剩余额度，其他临时资源尚未请求 |
| 设备拒绝 | poll 返回 allocation_failed，失败资源记录请求原因，未取回的请求标为放弃 |

计划结果按定义顺序借用至计划释放。执行诊断默认关闭，仅跟踪图声明资源，
不包含附件视图、内部常量和绑定组。内部常量超限由 begin 报告，不能归因给图纹理。
同一设备线程读取，返回的数组借用至执行对象下次修改，名称借用自计划。长期保存须复制名称。
通过导入和队列预检后开始新记录。预检失败保留上一轮，显式 reset 清空。
完成分配只说明已取得资源，后续录制或提交仍可能失败。失败清理保留本轮分配事实，
未取回的请求不推断为设备拒绝。结果不持有 GPU 对象。

## 定义与资源

- GRG01：Definition、Compiled Plan、Execution 分离
- GRG02：Compiled Plan 不可变
- GRG03：允许动态构建及一次性执行
- GRG04：Plan 复用验证兼容条件
- GRG05：显式逻辑 Resource Version
- GRG06：逻辑版本不等于物理资源
- GRG07：数据依赖不默认由注册顺序决定
- GRG08：区分保留和丢弃旧内容的写入
- GRG09：Discard 不证明完整初始化
- GRG10：支持 Range/Subresource Access
- GRG11：Imported Resource 通过 Execution Slot 绑定
- GRG12：Transient Resource 由 Execution 管理

## 依赖和编译

- GRG13：跨帧 Persistent Resource 默认外部拥有
- GRG14：Export 明确输出及所有权
- GRG15：Owner 交付不等于 GPU Ready
- GRG16：Setup 与 Record 分离
- GRG17：不强制 Pass 虚基类
- GRG18：首版无全局 Pass Registry
- GRG19：复用 Caors Callable/Erased Storage
- GRG20：实际访问符合声明
- GRG21：Bindless 遵守 GBP 保守访问契约
- GRG22：明确编译分析阶段
- GRG23：不强制分析阶段插件化
- GRG24：数据依赖与顺序依赖分离
- GRG25：必要输出及显式副作用为裁剪根
- GRG26：顺序约束不默认阻止裁剪
- GRG27：确定性拓扑排序
- GRG28：首版独立临时分配

## 执行与失败

- GRG29：兼容 GPU Resource Pooling
- GRG30：Memory Aliasing 后续优化
- GRG31：Aliasing 满足真实执行及同步条件
- GRG32：区分逻辑、录制、GPU 执行寿命
- GRG33：与 RHI 共享 Access 契约
- GRG34：无第二套 Barrier 权威状态
- GRG35：CPU Recording DAG 与 GPU DAG 分离
- GRG36：可选 Caors Jobs 录制
- GRG37：不机械映射 GPU 依赖为 CPU 依赖
- GRG38：首版串行录制统一提交
- GRG39：Pass 默认不自行 Submit
- GRG40：提交前失败丢弃未提交工作
- GRG41：不回滚已接纳 GPU 工作
- GRG42：退役手动回收 Graph Recorder
- GRG43：不强制 Presentation Frame
- GRG44：Execute 便利接口复用统一 Submission

## 实施

Normalize → Validate → Dependencies → Cull → Schedule → Lifetime → Allocation → Access → Freeze。执行绑定实际资源，准备全部必要 Pass，录制并验证后统一提交。Export 转移 owner 或写入外部资源。Presentation/Readback 各自遵守完成契约。退役 serial_graph 聚合生命周期、手动 recorder 回收和强绑定 frame slot。保留 RAW/WAR/WAW、裁剪及确定性排序思想。

## A04.7 Render Graph 与 Presentation 解耦

Render Graph Execution 不强制绑定 Window、Swapchain 或 Presentation Frame。一个 Render Graph Execution 可以服务离屏目标。Presentation 是由对应 View / 宿主目标按自身 Acquisition 与完成契约接入的输出路径。不同 View 可执行独立 Graph Execution，也可在资源依赖和录制/提交约束允许时共享已准备的执行数据。不得仅因共享 Render Snapshot 就推断必须共享同一 Graph Execution 或 Frame Context。

## GRG20–41 访问事实与失败传播

| 时点 | 责任方 | 复用与失效条件 |
|---|---|---|
| 图编译 | Graph 根据声明范围、版本、读写及副作用建立依赖和裁剪结果 | 可复用拓扑与约束，不能固化某次队列的最终状态、临时分配地址或 Canvas 当前纹理。 |
| 执行准备 | Execution 为导入槽绑定实际资源，核验设备代、用途、范围、格式、采样数和初始内容需求 | 若两个槽实际别名而计划假定独立，须重建相关依赖或拒绝执行。仅改变兼容资源身份时重新绑定并检查访问。 |
| 录制 | Pass 使用获准范围，Encoder 生成实际访问摘要 | 未声明访问须诊断。动态索引无法精确推导时使用已验证的保守覆盖，无法安全覆盖则拒绝。 |
| 提交 | GPU Core 按真实提交顺序衔接状态，由后端落实同步 | 图的拓扑不代表跨队列同步。首版按既定串行路径执行，涉及跨队列时须有真实同步依据，否则拒绝该路径。 |

示例：Pass A 只写 mip 0，Pass B 读取 mip 1。若其余层无有效初始内容，应拒绝该读取，不能从 Discard 或整张纹理的身份推断全部初始化。若 A 已接纳而后续提交失败，保留 A 的记录，按[录制与状态](../gpu/command-recording.md)隔离未确定的写入，不能回滚 A 或发布无效结果。下次执行即使复用同一计划，也须依据本次导入内容与队列事实重新校验。

## 颜色绘制

`recorder::draw_color` 先清空已声明可写的单级单层附件，再绘制三角列表。
管线和只读组由录制数据保活至编码完成，组内资源必须是图外不可变输入，
禁止把图中管理的资源经绑定组传入而绕过访问声明。首个调用方只绑定已发布的材质常量。
GPU 编码时复核归属、有效期、布局和附件格式。绘制失败时整批放弃。

`draw_opaque(color, depth, draws)` 接收同尺寸的单层单级颜色与深度输出，均须声明写。
复制绘制描述，管线和组的保活同上。组仅可引用图外不可变输入。空批次清除两份附件。
`draw_depth(depth, draws)` 仅写单层单级 Depth32，清为 1 并保存，空批次同样执行清除。
绘制描述和保活规则同上，管线不含颜色目标。连续绘制切换绑定组时加载本通道先前的深度。

### 固定导入与执行观察

已冻结的采样组需要与图中的物理资源一致。`import_texture` 可指定共享的固定纹理，执行时
与动态输入统一检查归属、描述及别名。图定义保活固定纹理。不能重绑固定槽。
`pass_observer` 在设备线程观察登记 Pass 最近一次被接纳的提交。裁剪、仅录制或拒绝
不会推进观察者，使用方仍需检查完成状态。观察者不增加依赖，也不保留无消费者的 Pass。

### 全屏采样

`recorder::draw_fullscreen` 读取单层单级的可采样颜色版本，写入同尺寸的另一颜色版本。
组 0 的绑定 0 为图中输入，绑定 1 为复制的 16 字节常量。管线和布局由调用方保活到编码。
执行准备时才根据实际分配创建视图和绑定组，常量随本次命令上传，跨视图不共享可变缓冲。

### 输出到交换链

[查看器](../../../examples/model_viewer/viewer.h)先按交换链的实际颜色格式准备
`encode_srgb`，将 `post_filter::to_surface(input)` 作为最后一个特性加入定义。
它声明采样读和副作用，通过 `recorder::draw_to_surface` 绘制。纯不透明终端也可在带副作用的 pass 中使用
`draw_surface(depth, draws, early)`，仅分配同尺寸深度，可选预写深度。
`draw_prepassed` 则在离屏颜色上执行同样的深度预写。预写后颜色首次清除，
深度加载，后续绑定切换同时加载颜色和深度。窗口首段必须清除，后续段只允许
同一命令编码器加载同一取图视图。每次执行至多写入一个
取得图像，图内不发布可供后续采样的版本。编译计划不持有窗口或取得资格。

原尺寸窗口可将 `recipe.to_surface(encode)` 作为末尾特性。若 Forward 没有附加滤镜、
配方的 HDR 与颜色键仍匹配原映射，目标为 RGBA8Unorm，色调映射程序声明
`granit_standard_filmic` 且编码程序支持 `granit_surface_filmic`，该特性直接从
HDR 输入完成曝光、色调映射、RGBA8 量化和 sRGB 编码。无人读取 `recipe.color` 时
渲染图可裁剪独立色调映射。需要读回同一中间结果或缩放时仍使用
`encode.to_surface(recipe.color, ...)`。显式指定输出尺寸时默认最近邻，可传第三个参数
`surface_filter::bilinear` 对线性预乘颜色先过滤再编码。双线性需要编码程序声明
`granit_surface_bilinear`，未指定尺寸时选择双线性会返回参数错误。

设备线程推进 `execution::poll` 至就绪后再调用 `swapchain::try_acquire`。
取得成功时调用 `execution::submit(device, image)`。执行检查资格、设备和尺寸，
编码时检查管线格式。未提供图像、尺寸不符或资格失效时不会提交。若已编码命令被
本地拒绝且仍可重用，只能用同一有效图像重试；换图像须放弃该批命令并重新准备。
提交接纳后，宿主用 `swapchain::present(image, receipt.observer->point())` 呈现。
暂忙且资格保留时只重试呈现。放弃时由宿主取消图像。双视图分别建立执行对象。
离屏图继续使用 `submit(device)`。

### 颜色图层

`draw_layer` 按批次顺序绘制无深度几何。首次加载取自图声明的 discard 或 preserve，
后续批次保留已有颜色。逐绘制的像素裁剪必须为非空且在附件内，未指定时恢复整个附件。
图层与已有版本的尺寸和格式必须一致，组中只允许图外不可变输入。

可选深度附件要求两个版本均声明 preserve，尺寸一致，深度格式为 depth32_float。
录制保留两个附件，空图层也不清屏。
