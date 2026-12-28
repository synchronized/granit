<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 材质系统

[目标设计](../README.md) · GMS。以下为重建契约，具体签名和实现以各任务验收为准。

## 123–126 从参数到 Uniform

包含 `<granit/rendering/material.h>`，链接 `granit::rendering`。
传入浮点向量时直接使用 `caors::vec2`、`caors::vec3` 和 `caors::vec4`。
CPU 上三分量向量占 12 字节，Uniform 成员仍要求 16 字节对齐。打包依据反射偏移，
不把 CPU 结构体的对齐方式当成着色器布局。

模板可用 `alpha_parameters` 指定两个 `caors::vec4` 参数的 ID，分别从第四分量读取透明度与
裁剪阈值。`sampled` 默认为假。设为真时保留整个绘制包，逐片元判断交给着色器。
未声明时不支持设置覆盖模式。迁移非不透明实例时新模板也须提供该声明。
定义取已加载的
Shader Library 快照、目标名称和片元入口。逻辑类型由参数声明提供，成员名用于找到
反射中的物理布局。下例使用同源采样着色器的 tint，省略错误处理。

```cpp
namespace rd = granit::rendering;
constexpr auto tint_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90001");
constexpr auto image_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90002");
constexpr auto sampler_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90003");
rd::parameter_desc params[] = {{tint_id, "颜色", "tint", caors::vec4{1, 1, 1, 1}}};
rd::resource_parameter_desc textures[] = {
    {image_id, "图像", granit::gpu::binding_kind::texture, {1}},
    {sampler_id, "采样器", granit::gpu::binding_kind::sampler, {2}}};
auto definition = rd::material_template::create({
    .family = "surface", .library = library, .shader = "sample", .entry = "main",
    .parameters = params, .resources = textures}).value();
rd::material_instance instance(definition);
if (instance.set(tint_id, caors::vec4{1, 0, 0, 1}).failed()) return;
auto packed = instance.pack().value();
```

无设备时，在同一实例上同时设置和清除多个数值覆盖。例如另一个模板定义了
颜色（沿用 tint_id）和系数（factor_id），一次编辑可以修改颜色并让系数恢复继承。

```cpp
rd::parameter_edit changes[] = {
    {tint_id, caors::vec4{1, 0, 0, 1}},
    {factor_id, std::nullopt}};
if (instance.edit(changes).failed()) return;
```

- `edit(changes)` 只在调用期间借用列表。重复 ID、类型不匹配、未知 ID 或非有限值
  使整批失败。失败、空列表和覆盖不变时保留修订及未发布候选。实际改变时整批只升一次。
  首次写入等于默认值的数值会建立显式覆盖，模板迁移时仍保留该选择。
- `instance.has_override(tint_id)` 查询是否显式写入，包括写入与默认值相等的值。
  `instance.clear_override(tint_id)` 恢复当前模板的默认值。两个接口都拒绝未知 ID。
  实际清除只递增一次修订并撤销未发布候选。重复清除成功且不撤销候选。
  已发布快照继续有效，直至下一次发布。清除数值用 `clear_override`，
  清除资源用 `clear_resource`。`has_override` 也可查询持续资源选择，临时输入不计入覆盖。
- 逻辑 ID 是调用方提供的非空 GUID，在同一个定义族内稳定。参数名和 Shader 成员名可分别修改。
  数值和资源共用 ID 与公开名称空间，两者各自唯一。
  模板保存不可变制品和布局，实例单线程编辑，无需创建设备。未知 ID、类型不符、
  非有限浮点或修订耗尽时拒绝更新，原值与修订保持不变。
- 材质处理指定组一个 Uniform 块中的 32 位浮点标量与向量、有符号和无符号整数标量。
  方阵用 `caors::mat3`、`caors::mat4`，矩阵数组用对应的 `caors::vector`，长度必须
  与反射一致，所有元素必须有限。每个参数对应一个成员。非矩阵仅允许单元素数组。
  矩阵维度和数组长度属于逻辑类型，主序和步长属于物理布局，换模板时重新打包。
  打包按反射偏移写入，填充清零。返回的字节快照不受后续编辑影响。
- 逻辑类型由制品生产者和参数声明约定。当前物理反射只验证宽度、对齐和范围，
  不从相同大小推断 Shader 的数值类型。纹理和采样器单独绑定。

`resource_parameters()` 返回模板持有的资源声明。每个纹理或采样器参数至少映射到
一个同类型槽位。反射中的每个采样槽必须恰好有一个来源。调用方只传参数 ID，
准备时才按当前模板展开绑定。

## 127–129 准备、发布与迁移

```cpp
rd::material_resources resources[] = {{image_id, image.ref()}, {sampler_id, sampler.ref()}};
auto candidate = instance.prepare(device, resources).value();
// 宿主推进实例，下一轮再查询。等待期间保留 candidate。
auto ready = candidate.poll(device);
if (ready.failed() || !ready.value()) return;
if (instance.publish(device, std::move(candidate)).failed()) return;
auto snapshot = instance.current(device).value();
```

每次准备复制资源标识并捕获参数修订。后发准备使此前的候选过期。宿主把外部引用
保活至发布，选择新资源时重新准备。控制线程串行编辑、准备、轮询和发布。
候选使用独立 Uniform 分配，上传完成且绑定创建成功才可发布。取消时直接释放候选，
已提交的上传继续由 GPU Core 排空。发布时复核实例、设备、修订和实际资源。
已有快照共享旧绑定和制品。新候选失败时旧组合仍可单独使用。

`migrate(next)` 仅接受同一族，按 ID 迁移显式覆盖，未覆盖项采用新默认值。
报告列出保留、删除和类型冲突的 ID。默认遇到不兼容覆盖整批拒绝，调用方可显式
指定 `migration_policy::drop_incompatible` 后重新迁移。迁移不隐式发布新绑定。

### 持续资源选择

同一设备上的多个材质可在设备线程分别选择同一个纹理视图和采样器。以下示例省略
错误恢复，沿用上面的颜色、纹理和采样器的 GUID。

```cpp
rd::material_resources selected[] = {{image_id, image.ref()}, {sampler_id, sampler.ref()}};
rd::parameter_edit values[] = {{tint_id, caors::vec4{0, 0, 1, 1}}};
if (instance.edit(device, selected, values).failed()) return;
if (other.edit(device, selected).failed()) return;
image.reset();
sampler.reset();
auto candidate = instance.prepare(device).value();
// 继续轮询并发布。下次只修改参数时无需再传纹理或采样器。
```

- `edit` 同步捕获输入。每个参数 ID 只能出现一次。
  资源必须匹配当前模板、设备和采样用途。数值可写入新值或用 `std::nullopt`
  清除显式覆盖。整批有改动时只递增一次修订，撤销旧候选。校验失败保留原状态。
  重传同一组仍有效的引用且数值覆盖不变时，修订和候选保持不变。释放原所有者后，
  已捕获的选择仍可用于准备，但不能再用失效的公开引用编辑。
- 未指定的资源参数沿用已有选择。只改数值也可直接用 `set`。
  连续调用 `set` 分别生效。重复写入相同的数值覆盖不会撤销候选，
  `edit(device, {}, values)` 校验设备关联后沿用纯数值规则。
  用 `edit(device, resources, values, clears)` 同批清除资源。`clears` 是资源 ID 列表，
  不得重复或与设置项重叠。清除未选择项不改变状态。
  `prepare(device, resources)` 仅补齐缺少的资源参数，临时输入仍须保活至发布。
  重复提供已选择的参数、缺项或设备不匹配均会失败。放弃候选不会清除持续选择。
- `clear_resource(id)` 清除单项。重复清除尚未选择的资源参数成功且不改变修订。
  最后一项清除后可关联新设备。原设备关闭后仍可清除。已发布快照及已录制命令各自保活。
- 设备丢失或主动更换时，宿主在控制线程调用 `detach_device()`。它撤销候选并放弃实例
  持有的当前快照和采样引用，保留逻辑修订、数值、覆盖模式及持续选择的 ID。
  宿主读取 `pending_resources()`，自行解析资源，在新设备首次重绑时用 `edit`
  同批设置或明确清除全部待恢复项。仍有待恢复项时 `prepare` 失败。首个成功重绑的引用决定设备，
  其他引用须属于同一代。之后照常准备和发布。临时输入不属于持续选择，须重新提供。
  排空旧设备的责任仍在宿主。命令保活原快照使用的资源，解绑不等待 GPU。
- 同族迁移保留 ID 和类型均相同的持续选择。例如图像参数 从槽 1 改到槽 3 和 4，
  无需重新提供视图。仅槽号相同不能继承选择。默认拒绝迁移时旧候选仍然有效，
  成功后须重新准备和发布。显式丢弃最后一项选择也会解除设备关联。
  资源寿命见[采样资源持有](../gpu/resource-ownership.md#采样资源持有)。

### 多个 Program 共用一份材质参数

主模板声明完整的可编辑参数。附加用途由同族的单入口模板提供物理布局。
例如主入口使用颜色和裁剪阈值，深度和阴影入口仅使用阈值。三个入口的阈值 ID
均为同一个 GUID（cutoff_id），成员名、偏移和绑定号可以不同。以下省略错误处理和宿主推进循环。

```cpp
auto leaf = color_layout.with_program("depth", depth_layout).value()
                .with_program("shadow", shadow_layout).value();
rd::material_instance leaves(leaf);
if (leaves.set(cutoff_id, 0.4f).failed()) return;
auto depth_bytes = leaves.pack("depth").value();
auto pending = leaves.prepare(device).value();
// 继续推进，直到 pending.poll(device) 成功且返回 true。
if (leaves.publish(device, std::move(pending)).failed()) return;
auto color = leaves.current(device).value();
auto depth = color.program("depth").value();
auto shadow = color.program("shadow").value();
```

- `with_program` 返回新模板，原模板不变。用途非空、区分大小写且不可重复。
  附加入口不能再包含附加用途。按 ID 验证参数子集和类型，不按名称或槽位猜测来源。
  调用方负责确认跨入口的语义对应。数值默认值、透明模式和常量裁剪判定沿用主模板。
- `pack()` 打包主入口，`pack(usage)` 只写目标布局需要的数值。资源仍按主模板
  提供一次，准备时展开到各入口。每个入口有独立的参数缓冲区和绑定组。
- 所有入口共用一次修订和发布。任一入口未就绪或失败都不能部分替换已发布快照。
  附加快照可独立持有，使用其自身布局解析绘制管线。未知用途返回 `invalid_definition`。
- 每个片元入口只选一个材质组，组内须有一个 Uniform 块。用途由调用方选择，
  此接口不自动调度 Pass，不推导 Feature，也不改变标准阴影路径。

## 130 绘制管线解析

```cpp
auto request = rd::draw_pipeline_request::begin(device, snapshot, library,
    "triangle", "main", gpu::texture_format::rgba8_unorm).value();
// 宿主推进实例后调用。空结果表示继续等待。
auto result = request.try_take(device);
```

默认使用第零组材质和无绑定的顶点入口。多组时，`material_template::create` 的末个参数
指定材质组号，`group_index()` 返回该值。同名字段和同号纹理、采样器只在该组内匹配。
其他组由调用方提供，不进入材质的参数映射或发布快照。附加用途可以采用不同组号。

以视图、光照、材质、对象表依次占用四组为例，组号由目标入口的反射确定。

```cpp
const gpu::bind_group_layout_ref groups[] = {
    view_layout.ref(), light_layout.ref(), snapshot.layout(), objects_layout.ref()};
auto request = rd::draw_pipeline_request::begin(
    device, snapshot, library, "mesh", "meshVS", gpu::texture_format::rgba8_unorm,
    {}, groups, {streams, attributes});
```

完整布局必须在材质组位置放入当前快照的布局。`begin` 在请求模块前执行
[设备绑定预检](../gpu/binding-pipeline.md#设备绑定预检)。顶点与片元入口声明冲突、
绑定需求超限或具体布局立即报告不兼容时，返回 `material_issue::incompatible`。
布局仍在等待时，模块请求可并行推进，调用方还须检查 `try_take` 的最终结果。

请求复制顶点流和属性声明。释放请求只撤回本次观察。开始图形通道时按相同顺序提供
[实际绑定组](../gpu/binding-pipeline.md#从入口创建管线)，材质槽传入 `snapshot.group()`。
材质组由片元入口定义，顶点阶段的对象数据使用外部组。

### Alpha Mask 与纯深度绘制

颜色、深度、阴影入口可以共用纹理、透明度和阈值参数。三个入口应调用相同的
逐片元裁剪函数，保留透明度等于阈值的片元。`material::discarded()` 只判断常量，
不能代替纹理裁剪。下面的深度入口没有颜色输出。

```cpp
auto depth = snapshot.program("depth").value();
auto request = rd::draw_pipeline_request::begin(
    device, depth, library, "fullscreen", "main", gpu::texture_format::none,
    {gpu::compare_mode::less, true}).value();
// 宿主推进并取得 pipeline 后录制。
if (encoder.begin_depth_pass({depth_view.ref()}, depth.group()).failed()) return;
if (encoder.draw(pipeline.ref(), 3).failed()) return;
if (encoder.end_pass().failed()) return;
```

`none` 要求启用深度比较。附件和加载约束见[纯深度通道](../gpu/binding-pipeline.md#152-深度附件)。
使用颜色编码深度的阴影入口仍需指定颜色格式，同时绑定深度附件。
同一个参数 ID 可在不同入口映射到不同成员或资源槽。例如，颜色入口的透明度在
`opacity`（偏移 0），深度入口在 `density`（偏移 16）。材质只需设置一次透明度。
同一张图也可分别绑定到槽 1 和槽 3，各模板应按本入口反射填写物理布局。

修改阈值后重新准备并发布，入口、布局与固定状态不变且原管线仍存活时可复用管线。
再次请求得到独立所有者。诊断时可通过 `device.inspect` 比较根记录的 `id`，
不能用两个公开句柄是否相等来判断复用。
完整调用见[安装消费者](../../../tests/regression/rendering/mask_case.h)。

## 材质与模板

- GMS01：Material System 不限定于 PBR
- GMS02：Material Definition 与 Instance 分离
- GMS03：CPU Instance 与 GPU Binding 分离
- GMS04：Material Definition 默认不可变
- GMS05：Prepared Material 与已发布 Binding 分离
- GMS06：Shader Definition 与 Material Definition 不重复维护权威信息
- GMS07：不强制每个逻辑定义对应独立文件
- GMS08：不默认保留职责重复的 Material Template GPU
- GMS09：CPU Material Instance 不强制依赖 Device
- GMS10：Granit 不依赖 Gneiss Asset Ref
- GMS11：资产资源解析由外部调用方负责
- GMS12：区分 Authoring、Logical Parameter、GPU Parameter

## 参数和绑定

- GMS13：允许复用 Caors Data Value / Schema
- GMS14：渲染热路径不强制动态 Value 查询
- GMS15：Parameter ID 与名称、索引、GPU Offset 分离
- GMS16：支持稳定逻辑 Parameter ID
- GMS17：参数重命名不默认改变逻辑身份
- GMS18：CPU 参数可变编辑
- GMS19：GPU Binding 默认采用不可变发布语义
- GMS20：旧 Binding 由实际使用者保活
- GMS21：不强制每次参数修改创建独立 Buffer
- GMS22：不强制每个 Material 独占 Uniform Buffer
- GMS23：参数存储允许 Pooling、COW 和安全复用
- GMS24：Scene、View、Pass、Material、Object、Draw 参数分离
- GMS25：逻辑参数作用域不等于物理 Bind Group
- GMS26：Binding Convention 独立于 GPU Core
- GMS27：区分 Material、Geometry、Technique、Device Feature
- GMS28：Pipeline State 不默认生成 Shader Variant

## 版本与发布

- GMS29：保留有意义的 Shader Variant 分类优化
- GMS30：Material 不绑定唯一 Graphics Pipeline
- GMS31：Pipeline Resolution 使用完整渲染条件
- GMS32：复用统一 Pipeline Service
- GMS33：不重复实现 Material 专用 Pipeline Creation
- GMS34：Render Technique 与 Render Graph Pass 分离
- GMS35：PBR 作为可选标准渲染技术
- GMS36：Render Scene 不依赖具体 PBR 实现
- GMS37：保留结构化 Material Migration Report
- GMS38：参数迁移与持久化资产迁移分离
- GMS39：不静默执行不明确的参数类型转换
- GMS40：Material Hot Reload 失败时保留旧有效 Binding
- GMS41：不强制同步完成 Material Preparation
- GMS42：退役旧 Serial Graph PBR 兼容适配层
- GMS43：Granit 不自行管理 Gneiss Material Asset 生命周期
- GMS44：Material 更新遵守 GPU Submission、预算及发布契约

## 实施

Definition → CPU Instance → Prepared Material → immutable Binding。参数 revision 与资源版本需在发布时重新验证。旧 binding 保活实际参数存储。Pipeline Service 按 technique、geometry、target 解析。稳定参数 ID 作用域为 definition。迁移报告不静默丢失 override。通用材质层可独立于 PBR 使用。标准 Forward PBR 仍纳入 M7 验收。旧 serial adapter 退役。

## GMS05–08、19–24、30–44 发布边界

| 输入或结果 | 负责方 | 允许改变的内容 |
|---|---|---|
| 材质资产、参数覆盖、纹理或着色器资产引用 | Gneiss 或独立调用方 | 解析稳定参数身份和实际依赖，选择资产版本。不把 Asset Handle 传入 Granit。 |
| Definition、CPU Instance | Granit Material | 校验逻辑参数与覆盖。公共 material_template 名称不要求再创建一份具有相同职责的 GPU 对象。 |
| Prepared Material、Binding | Granit Material | 按实际接口打包并持有准备所需输入。候选未通过复核前不能改写已发布绑定。 |
| 具体绘制条件与降级 | Render Pipeline | 按 Technique、Geometry、附件和设备条件向统一 Pipeline Service 请求，依据[管线与视图](render-pipeline.md)决定本次绘制。 |

材质就绪只保证相应参数和绑定可用。无需等待所有可能的 Pipeline 变体才能发布材质。相同 Binding 可以用于兼容的多个绘制请求，不能把某个 View 当前使用的 Pipeline 记录成材质的唯一选择。

### 发布时复核

1. 捕获定义版本、实例身份与参数修订、实际 Shader 接口与代码依赖、纹理或几何表示的相关版本及设备代。按实际依赖选择字段，不用单一帧号代替。
2. 在控制域中把版本复核与替换当前引用作为同一个决定。若目标已移除、输入已过期或设备已更换，拒绝发布。丢弃候选持有的引用，已接纳的上传继续排空。上游资产选择更新与 Granit 内部绑定更新各自在归属域验证。
3. 失败时仅保留仍可合法使用的旧组合。接口改变时禁止拼接新布局和旧绑定。可继续使用完整兼容的旧组合，否则走显式缺失策略。设备丢失后旧绑定不能回退到新设备。
4. 不可变约束覆盖实际参数字节的使用区间。允许池化、切片或写时复制。任何旧快照、录制或在途工作仍可能读取时不得原地覆盖。只有实际使用结束才可复用相应区间。

例：参数修订 8 先开始准备，修订 9 先发布。修订 8 完成后只做清理，不能把当前绑定退回 8。若修订 7 的命令仍在途，其实际参数区间继续保活。不要求同时保留三份完整材质对象。

## 验收

[CPU 测试](../../../tests/unit/rendering/material_test.cpp)检查迁移、布局、非法输入和打包快照。
[模拟设备](../../../tests/unit/gpu/mock/rendering.inc)约束参数缓冲区预算，检查发布与释放。
[独立消费者](../../../tests/regression/rendering/material_case.h)用两份绑定先后录制红色与蓝色，
在新版本发布后统一检查两个回读结果，覆盖过期候选、交叉设备和撤回管线请求。

## 150 标准材质与自定义 Slang

标准渲染向用户开放 Slang 接入。满足相应技术约定的入口可以替换默认着色器，
复用材质、视图及该技术提供的场景和光照数据。每种技术明确可用输入，离线检查
逻辑接口及双目标布局，运行时按目标反射复核。约定只在标准渲染层生效。
通用 GPU 与自定义 Feature 保留显式布局。首个配置为无光照、无纹理的颜色输出。

包含 `<granit/standard/material/surface.h>`，链接 `granit::standard`。
`standard_surface::create` 在创建模板时声明透明度和阈值来源。
独立无光照入口的片元第 0 组第 0 项为 48 字节 Uniform。标准光照入口在第 1 组
复用相同常量布局，贴图模板追加五对资源，见[标准贴图材质](../../reference/standard.md#标准贴图材质)。
使用安装包的
[共享声明](../../../include/granit/standard/slang/surface.slangh)，将宿主编译器的 include
解析器指向安装的 include 目录。直接编译[默认入口](../../../include/granit/standard/slang/unlit.slang)
或按[自定义样例](../../../tests/shader_tools/custom.slang)编写片元函数。

```slang
#include "granit/standard/slang/surface.slangh"

float4 main() : SV_Target0 {
  return granit_surface.base_color;
}
```

输出为线性 RGBA，入口返回 `float4 : SV_Target0`。顶点入口暂以 SV_VertexID 生成位置。

| 成员名 | 字节偏移 | float4 分量 | 默认值 |
|---|---|---|---|
| base_color | 0 | 线性 sRGB 基色、覆盖率 | 1, 1, 1, 1 |
| emission_metallic | 16 | 线性自发光 RGB、金属度 | 0, 0, 0, 0 |
| surface_factors | 32 | 粗糙度、遮蔽、法线强度、透明裁剪阈值 | 1, 1, 1, 0.5 |

使用 `standard_surface::create(library, "custom", "main")` 生成模板，
将结果传给 `material_instance`，用 `standard_surface::base_color` 等稳定 ID 设置参数。
发布、迁移和失败保留规则沿用通用材质。无光照默认入口只使用基色与自发光。
参数值须有限，数值范围由技术解释。逻辑成员名称由离线定义提供，不能依赖回译后的标识符。
物理反射核对偏移、宽度、数量和对齐，源码的浮点类型由制品生产者保证。
