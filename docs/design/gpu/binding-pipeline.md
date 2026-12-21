<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 绑定与管线对象

[目标设计](../README.md) · GBP。以下为重建契约，具体签名和实现以各任务验收为准。

## 显式绑定的调用路径

调用方先描述绑定编号、种类、可见阶段与最小字节数。通过实例推进，每个请求成功取值后
再发起依赖它的操作。描述数组只借用到请求返回。下例省略取值和错误处理。

```cpp
gpu::binding_layout fields[] = {
    {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::vertex, 64}};
auto layout_request = device.request_bind_group_layout(fields);
// layout 为取回的所有者，constants 以 uniform 用途创建
gpu::binding entries[] = {{0, constants.ref(), 0, 64}};
auto group_request = device.request_bind_group(layout.ref(), entries);
gpu::bind_group_layout_ref groups[] = {layout.ref()};
auto pipeline_request = device.request_pipeline_layout(groups);
```

组内按编号匹配，管线布局按数组下标确定组号。绑定组保留具体资源，管线布局仅保留布局。
释放公开所有者后，旧引用不能建立新绑定。已建立的依赖继续有效。

`device.binding_limits()` 给出组数、每组上限、Uniform 和 Storage 的偏移对齐、
最大绑定范围和动态绑定数量。偏移和大小以字节计。创建时检查静态基址与范围，
录制时检查动态偏移。首版支持普通 Uniform、只读及读写 Storage、
可过滤的二维颜色视图和普通采样器。读写 Storage 不接受顶点可见性。

`request_pipeline_layout(groups, requirements)` 的第二项可选，使用 `shader_binding`
逐项核对组号、编号、类型、可见阶段和最小范围。调用方提供显式声明，
接口不从着色器二进制自动推导。实际入口与 Pipeline 的匹配仍由管线创建验证。
[独立消费者](../../../tests/backends/common/bindings.inc)覆盖两组布局、交换组号、
偏移对齐和跨设备拒绝。

### 设备绑定预检

应用拿到 [Shader Library](../rendering/shader.md#从-program-到运行库) 的入口后，可在宿主线程
同步调用 `device.check_shader_bindings`。传一对顶点和片元入口，顺序不限，
或传单个计算入口。此调用只借用输入到返回，不创建设备对象。

```cpp
// vertex 和 fragment 是从各自反射快照查到的入口。
gpu::reflected_entry stages[] = {*vertex, *fragment};
auto checked = device.check_shader_bindings(stages);
if (checked.failed()) return report(checked.error());
```

预检按静态绑定计算。同组同槽跨阶段必须同类，取更大的最小范围，整条布局计一次，
每个可见阶段各计一次。使用当前设备授予的组数、编号、范围、各类资源和累计额度。
声明冲突返回 `invalid_argument`，设备或管线路径不支持返回 `unsupported`，
关闭后返回 `cancelled`。

预检只覆盖所选入口的绑定需求。最终布局可能有额外槽位、更宽的可见性或动态绑定，
创建布局和管线时仍需检查。离线限制见 [Portable 资源预算](../rendering/shader.md#portable-资源预算)。

### 等价布局与独立所有权

调用方直接使用描述数组，不需要计算键或管理缓存。同一设备上，以下两个请求可以分别取值、
取消或释放。用一个结果创建绑定组，用另一个结果创建管线布局，二者仍然兼容。

```cpp
gpu::binding_layout fields[] = {
    {2, gpu::binding_kind::sampler, gpu::shader_stage::fragment},
    {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment, 16}};
auto for_group = device.request_bind_group_layout(fields);
std::swap(fields[0], fields[1]);
auto for_pipeline = device.request_bind_group_layout(fields);
```

- 绑定组布局按编号排序，完整比较编号、种类、可见阶段、最小字节数和动态偏移标志。
  重复编号仍是输入错误。管线布局按组号依次比较各组内容，组数和顺序都有意义。
  `requirements` 只约束本次请求，每次都校验，不改变布局内容。
- 哈希只缩小查找范围，不是公开身份或持久化键。相同哈希仍须核对完整描述。
  两种布局和不同设备互不替代，绑定组及其资源不进入布局缓存。
- 同设备的等价请求可共用尚在创建的底层布局。单个请求取消或分配公开身份失败，
  不改变其他请求的结果。后端创建失败时，后续请求可以重新创建。
  缓存只保留弱引用，最后一个所有者和依赖释放后，不保证下次复用原对象。

### 动态偏移与小常量

在布局中为缓冲区设置 `dynamic = true`，绑定组给出固定基址和单条记录大小。
`pipeline_limits().dynamic_offsets` 表示录制支持。按组号、组内绑定编号升序为每个动态项提供一个
32 位无符号字节偏移，静态项不占位。每次调用复制数组。数量、对应类型对齐或
基址加偏移后的完整范围不合法时返回 `invalid_argument`，可以修正后重新录制该次调用。

可移植路径把小常量放入显式 Uniform 绑定。例如片元着色器读取一个四分量颜色，
绑定大小为 16 字节。调用方在帧内按 `uniform_offset_alignment` 对齐分配两个片段，
在通道前上传，待提交完成后才复用相同字节。下例假设布局只有这一项动态绑定，
`stride` 为对齐后可用 32 位表示的记录间距。

```cpp
std::uint32_t offsets[] = {0};
check(encoder.begin_render_pass(view, attachment_load::clear, group.ref()));
check(encoder.draw(graphics.ref(), 3, offsets));
offsets[0] = stride;
check(encoder.draw(graphics.ref(), 3, offsets));
check(encoder.end_pass());
```

计算使用 `encoder.dispatch(kernel.ref(), group.ref(), x, y, z, offsets)`。
Storage 可按 `storage_offset_alignment` 切片，也可绑定固定长度数组由着色器索引。
不自动改写着色器或分配常量缓冲区，暂不提供原生推送常量。

## 从入口创建管线

先用 `device.pipeline_limits()` 查询当前能录制的管线。`graphics` 表示图形路径可用，
`max_bind_groups` 限制图形管线组数，`max_workgroups` 分别限制分派的三个轴。
独立布局按 `binding_limits()` 创建。图形可写 Storage、计算多组、计算纹理或采样器
在创建管线时返回 `unsupported`。

图形通道接受单个 `bind_group_ref`、引用数组或 `std::span<const bind_group_ref>`。
数组按管线布局的组号连续排列，未使用的中间组也要创建空布局和空组。
例如相机在组 0，对象表在组 3，两个中间组可以复用同一空组。

```cpp
const gpu::bind_group_ref groups[] = {camera.ref(), empty.ref(), empty.ref(), objects.ref()};
auto started = encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, groups);
```

录制成功后可以释放各组的公开所有者。绘制前检查组数和每组布局是否匹配，
提交时检查所有输入范围是否已初始化。纯深度通道使用同一规则。

无绑定计算入口使用零组布局，在计算通道内调用 `encoder.dispatch(kernel.ref(), 1)`。
单组布局必须显式传入匹配的组。传错组数或超出任一轴限制时拒绝该次录制。

先取回模块和显式管线布局。计算入口和图形入口由参数位置指定阶段。下例的计算布局
在第 0 组第 0 项声明 16 字节读写 Storage，图形布局以 `request_pipeline_layout({})` 创建。

```cpp
auto compute = device.request_compute_pipeline(layout.ref(), {kernel.ref(), "main"});
auto draw = device.request_graphics_pipeline({
    .layout = empty_layout.ref(),
    .vertex = {vertex.ref(), "main"},
    .fragment = {fragment.ref(), "main"},
});
```

入口名不能为空或包含零字节。调用返回后可释放输入字符串、模块与布局。
用 `instance.poll()` 推进并分别 `try_take()`。请求失败不会交付管线。
浏览器通过 WebGPU 异步创建。原生驱动创建在发起调用内完成，可能耗时。
取消可阻止结果交付，不能中断已进入驱动的调用。

### 同一设备的管线请求

在设备宿主线程上可以连续发出多个请求，无须等待前一个完成。仍由实例推进，
不允许多线程同时操作设备。下面两个请求共享一次创建，各自独立取值或取消。

```cpp
auto first = device.request_compute_pipeline(layout.ref(), {module.ref(), "main"});
auto second = device.request_compute_pipeline(layout.ref(), {module.ref(), "main"});
first.cancel();
// 继续通过实例推进并对 second 调用 try_take()。
```

计算与图形请求分别按规范化布局、各阶段的完整模块代码与入口名、适用的颜色格式和
采样数匹配。设备先验证借用、能力及描述，再查找在途或仍存活的对象。哈希相同仍比较
完整输入。模块保留代码，管线保留入口名与依赖。每个成功请求获得独立身份。
已接纳的创建即使没有等待者也会排空。失败由各请求分别观察，下一次请求可以重试。
关闭阻止新请求和未完成的交付，仍等待后端回调。索引只持有弱引用，最后一个所有者、
命令和在途工作释放后不保证驻留。

### 驱动缓存与预热

在设备宿主线程上用 `device.pipeline_limits().driver_cache` 查询显式驱动缓存。
支持时，可用 `device.import_driver_cache(bytes)` 合并同一应用此前保存的可信快照，
用 `device.export_driver_cache()` 取得独立的 `caors::byte_buffer`。文件和存储策略
由应用管理。导入只借用到返回。格式、设备、驱动版本或完整性检查失败时返回
`invalid_argument`，保留原缓存，可继续创建。校验用于发现意外损坏，不能鉴别来源。
浏览器不提供快照，两项操作返回 `unsupported`。成功导入不保证后续驱动命中。

```cpp
auto warm = device.request_compute_pipeline(layout.ref(), {module.ref(), "main"},
                                            pipeline_use::warmup);
auto draw = device.request_graphics_pipeline(desc, pipeline_use::warmup);
```

按项保存请求，通过实例推进后分别调用 `try_take()`。仅预热驱动时检查结果后释放
管线，有显式缓存时可导出快照。需要驻留时把成功的管线移入应用自己的集合，
保留至使用完毕。两种方式都走普通创建路径，支持在途合并与独立取消。无显式缓存
时也可以预先创建并持有管线，释放后不保证加速。预热不改变原生创建可能阻塞的约定。

`device_desc::warmup_capacity` 默认 8，零禁用预热。每个已接纳的预热观察者占一项，
取走结果后释放，取消仍需推进至该请求排空。满额立即返回 `request_issue::warmup_full`，
本项未排队，可稍后重试。普通请求不占用或受限于该额度。

首批可移植颜色用例以顶点编号生成三角列表，片元在位置 0 输出四分量浮点颜色。
单个 RGBA8、BGRA8 Unorm 或 RGBA16Float 颜色附件，单采样，默认无混合，可选[顶点流](#顶点流索引与实例)和[深度附件](#152-深度附件)。原生端要求动态渲染。
计算样例使用固定工作组大小。原生端按实际入口检查阶段、设备工作组限制和静态绑定范围，
计算 Storage 允许[单一运行时数组](../rendering/shader.md#宿主编译与定义)。
公共管线描述没有推送常量入口。[标准前向片元](../../../include/granit/standard/slang/forward.slang)
已使用跨阶段输入。[宿主联合编译](../rendering/shader.md#program-联合编译)检查位置、类型与插值，
范围限于支持的标量和向量。浏览器创建管线时仍由 WebGPU 校验实际接口。
首批样例不保证两端接受的全部着色器特性一致。

[后端消费者](../../../tests/backends/common/pipeline.inc)从[双端测试制品](../../../tests/support/shaders/portable.h)
选取 WGSL 或 SPIR-V，计算入口通过 `shader_library` 按当前目标取得。
测试覆盖阶段错误、入口缺失与布局不兼容的拒绝。
[模拟测试](../../../tests/unit/gpu/mock/lifecycle_test.cpp)另引入
[固定字序列](../../../tests/support/shaders/pipeline_words.h)，两组证据分开核对。

## 布局与绑定

- GBP01：逻辑参数、物理 Binding Plan、GPU Binding Object 分离
- GBP02：GPU Core 保留显式 Binding API
- GBP03：Bind Group Layout 支持规范化内容 Key
- GBP04：Device-local Layout Interning
- GBP05：Hash Collision 不得导致错误复用
- GBP06：内部对象复用与公开 Owner 分离
- GBP07：独立 Owner 销毁不影响其他公开身份
- GBP08：Pipeline Layout 不绑定具体 Resource Table 实例
- GBP09：Resource Table Layout 与实际资源集合分离
- GBP10：支持 Dynamic Buffer Offset
- GBP11：Dynamic Offset 遵守实际 Device Limits
- GBP12：Dynamic Uniform 与 Frame Allocator 组合

## 资源表与访问

- GBP13：支持 Storage Buffer Array 等替代方案
- GBP14：研究统一 Small Constants 逻辑表达
- GBP15：Portable Profile 优先使用 Uniform Lowering
- GBP16：Native Push Constant 作为可选优化
- GBP17：Explicit Binding 作为首版验收基线
- GBP18：Bindless 不作为所有渲染技术的必需能力
- GBP19：CPU Slot Identity 与 GPU Index 分离
- GBP20：CPU Slot 使用 Generation 校验
- GBP21：Slot 复用必须考虑实际 GPU 使用寿命
- GBP22：推荐逻辑不可变的 Resource Table Version
- GBP23：旧命令保活实际 Table Version
- GBP24：Table Version 保活实际资源依赖
- GBP25：Descriptor Version 具有容量预算
- GBP26：不强制每次更新完整复制 Descriptor Table
- GBP27：Bindless 动态访问需要保守或显式访问声明
- GBP28：Reflection 不证明动态访问的实际资源集合

## 管线创建与预热

- GBP29：无法证明精确范围时采用保守策略
- GBP30：Shader Build Cache、Pipeline Object Cache、Driver Cache 分离
- GBP31：Driver Cache 验证 Backend 兼容性
- GBP32：无效 Driver Cache 不阻止正常 Pipeline 重建
- GBP33：Pipeline Creation 支持 Single-flight
- GBP34：Pipeline Waiter 独立取消
- GBP35：异步创建拥有实际输入及依赖
- GBP36：Warmup 与普通创建共享执行设施
- GBP37：区分 Driver Warmup 与 Resident Pipeline Warmup
- GBP38：Warmup 支持有界接纳及单项结果
- GBP39：GPU Core 不隐式选择业务 Fallback Pipeline
- GBP40：高层 Render Pipeline 决定 Pending / Failed 降级策略

## 实施说明

Layout key 规范化并比较完整描述。共享内部不可变记录，每个公开 Owner 独立身份。Pipeline Layout 只描述结构。Dynamic Offset 按设备限制校验范围与对齐。小常量 lowering 需与编译器一致，每次设置拥有命令级数据。Table Version 保护录制和在途工作，CPU generation 不能保护 GPU 中长期保存的旧 index。索引数据与 table epoch 必须匹配。未知动态访问保守声明，不能合法同步则拒绝。Pipeline single-flight 按 device 与规范化创建输入，拥有异步描述及依赖。等待撤回不取消实际生产者。Warmup 共享创建服务，区分 driver blob 与 resident object。缓存预算及失败重试策略待细化。

## 基础创建与缓存职责

直接创建路径只验证实际设备、模块、入口、布局与状态。Pipeline Service 复用该路径完成合并请求、缓存和预热。Material 与 Render Pipeline 提供条件和降级决定，避免另外维护等价的创建服务。

| 复用对象 | 核对内容 | 必须区分的情况 |
|---|---|---|
| CPU 着色器产物 | GSH30 的构建键与实际内容 | 同一源码的不同目标、选项或依赖 |
| Device 内部布局 | 规范化结构、绑定类型、可见性、数量及布局约束 | 哈希冲突、设备代次变化、元素或动态偏移约束变化 |
| 实际 Pipeline 与在途创建 | 同一设备代和等价的完整创建输入，包括代码、入口、特化参数、布局及适用的顶点、附件、深度、采样和固定状态 | 相同接口但代码不同、附件格式或采样数变化、不同设备。动态值不进入固定状态键，但动态状态声明需要核对。 |
| 驱动缓存 | 仅在所选后端提供能力时使用并核对兼容信息 | 无显式驱动缓存能力时直接创建，不要求浏览器暴露 Vulkan 风格的缓存文件。 |

三类缓存与布局复用各自按作用域判断，未规定四个独立管理器。创建合并与对象复用必须采用一致的等价判断。单个等待者退出不撤销已接纳创建，过时代次的结果不得进入新设备缓存。Portable 路径先验收显式绑定与 Uniform Lowering，再验证可选扩展。

## 图形管线特化

`gpu::graphics_pipeline_desc::specialization` 及 `draw_pipeline_request::begin` 的末参数
按顶点、片元入口分别借用 `pipeline_constant` 序列至请求返回。首批覆盖资源接口与布局
不随取值变化的有符号 32 位整数。调用方通过
[入口反射](../../reference/modules.md)按声明名取值，也可直接提供 0 到 65535 的目标 ID。
不推断两端编号相同。未传项使用模块默认值，不从回译的代码推测默认值。
每阶段按 ID 排序，重复 ID 失败。省略和显式提供相同默认值可分别创建。
取值不参与离线变体键。业务允许值由调用方核对。

## 152 深度附件

标准不透明路径采用右手视图，近面深度 0、远面 1，清除为 1，比较用 less 且写入。
GPU 层以 `graphics_pipeline_desc::depth` 指定比较和写入，两者参与管线身份。
比较禁用时不能写深度，也不能绑定深度附件。普通颜色绘制继续使用默认值。

`begin_render_pass(color, load, inputs, depth)` 的可选 `depth_attachment` 单独指定
视图、清除或保留、清除值。首版为只作附件的 depth32_float，与颜色视图有效尺寸一致，
单层单级，结束后保存。保留操作需在提交顺序上已初始化。输入检查失败不进入通道，
管线与实际深度附件不匹配时拒绝绘制。已录制的命令保留附件直到安全退休。

纯深度通道使用同一套管线、深度比较与初始化规则。示例省略请求推进和错误处理。

```cpp
gpu::graphics_pipeline_desc desc{layout.ref(), vertex, fragment};
desc.color = gpu::texture_format::none;
desc.depth = {gpu::compare_mode::less, true};
auto request = device.request_graphics_pipeline(desc);
// 等宿主推进并取回 pipeline 后录制。
if (encoder.begin_depth_pass({depth_view.ref()}, group.ref()).failed()) return;
if (encoder.draw(pipeline.ref(), 3).failed()) return;
if (encoder.end_pass().failed()) return;
```

`none` 仅表示管线不绑定颜色附件，不能用于纹理创建。仍需提供无颜色输出的片元入口，
可按阈值丢弃片元。必须启用深度比较并保持默认混合模式。仅颜色、颜色加深度与纯深度
管线互不兼容。纯深度结果可在下一通道加载，当前不支持将深度纹理作为采样输入。
标准阴影仍使用[编码颜色的阴影图](../rendering/render-pipeline.md)。

## 顶点流、索引与实例

图形管线可将对象表作为顶点阶段的只读 Storage。Vulkan 对运行时结构数组
支持从偏移零开始的单个数组，每个元素由紧排的 float4 字段组成。
布局的最小绑定范围至少容纳一条完整记录。调用方按实际实例数检查容量，
绑定起点只应用一次。宿主 shader_tools 的通用反射仍有独立限制。

`graphics_pipeline_desc::vertices` 借用流布局和属性到创建请求返回，按流下标绑定。
本版支持 8 个流、16 个位置，四字节对齐，步长 4–2048，属性不跨步长。
每个流按顶点或按实例前进。格式支持 float1–4 与归一化四通道 8 位颜色。
管线身份包含步长、步进方式、位置、格式和偏移，排除实际缓冲区和绘制范围。

录制时调用 `encoder.draw_geometry(pipeline, input)`。输入借用到返回，随后命令保活实际缓冲区。
`first`、`count` 按元素计，有索引时按索引计。绑定偏移按字节计。
`vertex_count` 给出可引用的顶点数，上传方保证实际索引值小于它。实例从 0 开始。
录制检查用途、归属、范围、步长和对齐，提交检查实际访问范围的初始化。
索引绘制保守覆盖完整顶点区间，实例流覆盖实例数量，包含记录间填充，末条记录允许省略尾部。
无流的程序化入口沿用 `draw`。

### 颜色混合

图形管线的 `blend_mode` 参与缓存身份。默认 replace 覆盖，source_over 使用直通源颜色，
premultiplied_over 使用预乘源颜色。两种 over 模式的目标均为预乘颜色，目标系数为
1−源 Alpha，输出 Alpha 为源 Alpha 加目标 Alpha 乘该系数。混合在线性空间执行。
