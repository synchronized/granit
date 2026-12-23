<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 着色器基础与语言

[目标设计](../README.md) · GSH / GSL。以下为重建契约，具体签名和实现以各任务验收为准。

## 着色器输入

- GSH01：Shader Source、Artifact、Module、Pipeline 分离
- GSH02：Compiler 不依赖 Device
- GSH03：GPU Core 不依赖 Toolchain
- GSH04：Granit 提供通用编译设施
- GSH05：Gneiss 负责 Asset Pipeline 与 Build Dependency
- GSH06：可注入 Include Resolver
- GSH07：Source Language 与 Target Format 分离
- GSH08：首版源码入口遵循[语言与编译](#语言与编译)的约定
- GSH09：Module 与 Entry 分离
- GSH10：允许单或多 Entry
- GSH11：Reflection 不等同 Caors Meta
- GSH12：不依赖 Native Layout

## 033 从目标代码请求模块

模块请求只接收制品提供的代码视图。调用方从成功编译的入口取得 `entry.code_view()`，
或按下例从已加载的制品库查找当前目标。输入只借用到发起调用返回，入口与阶段由后续
Pipeline 指定。示例分两次宿主事件执行。

```cpp
auto* artifact = library.find("scale");
if (!artifact) return report_missing_target();
auto code = artifact->code;
auto pending = device.request_shader_module(code);
```

```cpp
instance.poll();
auto result = pending.try_take();
if (!result) return;
if (result->failed()) return report(result->error());
auto module = std::move(*result).value();
```

GPU 层允许从[原生目标代码](../../reference/gpu.md#接入原生目标代码)构造借用视图。
[Vulkan 要求有效的 SPIR-V](https://docs.vulkan.org/refpages/latest/refpages/source/VkShaderModuleCreateInfo.html)。
完整语义及设备功能适配由制品生产者保证，外部输入应先用与目标匹配的工具验证。
GPU 的 SPIR-V 格式实现检查头部、指令边界和必要结构。原生后端私有编入 SPIRV-Reflect 1.4.350.0，
在模块创建时保留入口反射供[管线校验](../gpu/binding-pipeline.md#从入口创建管线)使用。
从源码构建原生后端需要 C 编译器。安装消费者无需反射头或编译工具链。
反射无法解析时返回 `unsupported`，不代替完整验证。浏览器等待编译信息与错误作用域。
目标不符返回 `wrong_shader_target`，代码错误返回 `invalid_shader`。
失败请求不发布身份。模块按设备和完整代码复用，详见下文。

[底层回归测试](../../../tests/backends/common/lifecycle.cpp)从双端程序库取得
[空计算入口](../../../tests/shader_tools/empty.slang)，验证目标不符、异步交付和取消。
[内部故障测试](../../../tests/backends/internal/shader_fault.cpp)单独构造截断的 SPIR-V 和错误 WGSL，
检查错误分类和浏览器诊断位置。更新方法见[构建指南](../../guides/build.md)。

## 从 Program 到运行库

完整程序按[归档协议](shader-library.md)交付。材质通过精确键取得所属阶段组合。
以下为独立阶段的交付路径。Shader Tools 和 GPU SDK 各自构建，
双方无需链接对方。宿主从一次成功的 `session.compile` 或 `program_cache::compile`
取得 Program，按交付目标选择 `target_artifact`，对每个未修改的 `entry_artifact` 调用
[encode_stage](../../../include/granit/shader_tools/artifact.h)。

```cpp
// 宿主只链接 granit::shader_tools。entry 是已验证的片元阶段。
auto encoded = granit::shader_tools::encode_stage(entry);
if (encoded.failed()) return report(encoded.error());
auto bytes = std::move(encoded).value();
```

宿主自行选择存储方式。运行时从可信来源取回完整字节，指定逻辑名称。
独立阶段使用不同名称。同名的 SPIR-V 和 WGSL 可共存。

```cpp
// 运行时只需 granit::gpu，fragment_bytes 在加载返回前保持有效。
namespace gpu = granit::gpu;
gpu::encoded_shader inputs[] = {{"surface", fragment_bytes}};
auto library = gpu::shader_library::load_encoded(inputs);
if (library.failed()) return report(library.error());
auto* fragment = library.value().find("surface");
if (!fragment) return report_missing_target();
```

- `entry_artifact::constants` 保存该目标入口实际使用的图形管线整数特化项。
  宿主按目标查询 Slang 声明和入口使用记录，以声明名对齐逻辑项，编号按目标独立保存。
  `gpu::reflected_entry::specialize(name, value)` 查询当前阶段，返回可直接传给管线的
  `pipeline_constant`，缺少声明时返回空。默认值在 `constants` 中，省略时由模块提供。
- v2 格式采用小端整数、长度前缀和末尾 SHA-256，记录目标格式、阶段、实际入口名、
  绑定、成员字节布局、特化项名称、目标编号、类型和默认值及目标代码。保留物理反射 `layout`。WGSL 有同源 SPIR-V 校验结果时，
  编码优先使用 `paired_layout` 中的原始字段名和布局，避免回译把多个字段合并。
  仅传递 GPU 接口需要的数据，无法从字节还原整个 Program。
- 解码校验摘要、版本、长度及结构，再复用 `shader_reflection::create` 和
  `shader_library::load` 的校验。任一阶段失败时不发布部分库。加载成功后可以释放输入。
  摘要用于发现损坏，调用方仍须确认来源可信。运行时不会重新执行 Slang、Tint 或 spirv-val。
  格式版本不支持时应使用匹配 SDK 的宿主工具重新构建。
- Granit 不分配资产身份，不制定变体收集和发布策略。Gneiss 负责 GUID、逻辑名称映射、
  CAS、包索引、调度及批次发布。独立应用无需引入 Gneiss。

## 086–087 离线制品与模块复用

包含 `<granit/gpu/shader_library.h>`。不需要实例或设备即可从已解码的目标代码和
反射记录构建不可变库。反射由制品生产者提供，可单独持有。下例的入口读写
元素类型为 `uint4` 的 Storage 运行时数组。示例省略失败处理。

```cpp
gpu::shader_binding bindings[] = {{0, 0, gpu::binding_kind::storage_buffer,
                                   gpu::shader_stage::compute, 16}};
gpu::shader_member members[] = {{"dest", 0, 0, 0, 16, 16, 16, 0}};
gpu::reflected_entry entries[] = {{"main", gpu::shader_stage::compute, bindings, members}};
auto reflection = gpu::shader_reflection::create(entries).value();
gpu::shader_artifact artifacts[] = {{"scale", code, reflection}};
auto library = gpu::shader_library::load(artifacts).value();
auto* item = library.find("scale");
if (!item) return;
auto* entry = item->reflection.find("main", gpu::shader_stage::compute);
if (!entry) return;
auto layout = device.request_pipeline_layout(groups, entry->bindings);
auto module = device.request_shader_module(item->code);
```

入口按名称与单一阶段区分，绑定可见性须等于该阶段，组内编号唯一。
成员按所属缓冲区的相对字节偏移描述，要求对齐为二的幂，固定数组步长符合元素对齐。
同一绑定内的成员名称唯一，覆盖范围不能重叠或超过最小绑定大小。运行时数组
只校验首元素能否放入最小范围，实际长度由有效绑定范围决定。

同名制品允许不同目标，库只复制当前目标的代码、名称和完整反射。
整批中缺少当前目标时加载失败。查询其他格式返回空。
返回的指针和视图借用对应快照。已提交的模块请求独立保留所选代码，不保活整库。
同一设备按目标代码内容共享在途或仍存活的模块，每次交付独立身份。失败不缓存。

更新时单独加载候选，再核对入口、布局并在目标设备创建模块和管线。全部成功后由
应用替换当前快照，任一步失败都可保留旧版本。加载只验证代码结构及反射内部一致性，
不解析源语言或证明反射与代码相符。实际资源访问仍按录制和提交检查。
当前输入为内存制品。编译和双目标反射比对见[宿主编译与定义](#宿主编译与定义)。

## 反射与布局

- GSH13：独立不可变 Reflection
- GSH14：Entry、Binding、Data Layout
- GSH15：Reflection 不替代 Access Tracking
- GSH16：显式 Variant 维度
- GSH17：Runtime Parameter 不默认生成变体
- GSH18：显式合法 Variant 集合
- GSH19：不默认笛卡尔积
- GSH20：设备兼容与业务功能选择分离
- GSH21：确定性选择
- GSH22：不隐式降低必要功能
- GSH23：CPU Library 与 GPU Module Cache 分离
- GSH24：Library 不绑定 Device
- GSH25：默认拥有不可变归档
- GSH26：Module 仅保活实际所需输入
- GSH27：保留独立 Shader 领域格式
- GSH28：Gneiss Artifact 承载领域 Payload

## 产物与工具

- GSH29：不强制单 Chunk
- GSH30：Build Key、Content Hash、Interface Hash 分离
- GSH31：GPU Identity 不用于持久 Cache Key
- GSH32：显式 Pipeline Layout
- GSH33：Reflection Layout Builder
- GSH34：拒绝不兼容 Binding
- GSH35：Pipeline 不可变
- GSH36：固定与动态状态分离
- GSH37：不静默忽略不支持状态
- GSH38：Hot Reload 独立候选
- GSH39：接口兼容独立于代码身份
- GSH40：Material 迁移不属 GPU Core

## 语言与编译

088–090 使用同一份 Slang 源码，由宿主直接生成 Vulkan SPIR-V 和 WebGPU WGSL。
Definition IR 描述通道、属性、变体与状态。目标运行库只消费制品。
顶点接口用显式位置声明，避免与语义编号混用导致两个目标分配不同的输入槽位。

- GSL01：只接受 Slang 作为用户着色器源码
- GSL02：不按 Backend 重复维护完整源码
- GSL03：Source 与 Target 分离
- GSL04：Portable 与 Native Extended Profile
- GSL05：Slang 双目标编译，Tint 只用于独立验证
- GSL06：锁定宿主工具版本并复验双目标布局
- GSL07：不长期维护两套主力源码
- GSL08：窄编译边界
- GSL09：首版不自研通用编译器
- GSL10：后期按需评估自定义着色器语言
- GSL11：领域 DSL 与 GPU 语言分离
- GSL12：独立 Definition IR
- GSL13：IR 不绑定文件语法
- GSL14：首版 Definition 与 Source 分离
- GSL15：不重复通用 Compiler IR
- GSL16：逻辑接口与物理布局分离
- GSL17：允许 Backend Binding Lowering
- GSL18：区分逻辑接口、绑定布局及代码身份
- GSL19：Portable 优先统一显式 Binding
- GSL20：真实跨平台验收决定编译器
- GSL21：DSL 不依赖 AssetManager
- GSL22：迁移不改变 Material 核心契约

## 宿主编译与定义

[源码分析](../../../include/granit/shader_tools/source.h)可独立于代码生成使用。
宿主用 `build_session::open({revision, reader})` 绑定不可变输入，随后调用
`analyze(roots, cases)`。读取器按逻辑路径返回文本，缺失用空可选值，读取故障返回
`caors::unexpected`。同一次分析只查询每个路径一次。跨调用的一致性由宿主保证。
会话限创建线程同步调用，禁止重入。结果自持有，访问器返回的视图借用自目录。

- 省略条件时无宏分析一次。显式条件键非空且唯一，分别传整数宏和可选的
  `entry_request`。普通函数默认仅列入声明，显式检查通过后才成为对应条件的入口。
- `declarations()` 列出根模块可反射的具名顶层声明。变量不代表实际绑定。
  `entries()` 支持顶点、片元、计算，记录模块路径、函数、返回与参数类型、条件和阶段。
  当前类型签名不覆盖参数修饰符或泛型约束，尚不能承诺重载的跨版本身份。
- `revision()` 覆盖快照修订、根与条件顺序、宏、显式请求和实际读取结果，包括缺失路径。
  任一根或条件失败时整次分析失败。完整调用及失败路径见
  [宿主消费者](../../../tests/shader_tools/host.cpp)。

使用 [Program 接口](../../../include/granit/shader_tools/program.h)时，在同一快照上调用
`session.resolve(catalog, request)`。首次导入可传 `{}` 自动选择唯一顶点加片元或单个
计算入口，键为 `default`。显式设置可共享顶点或指定纯深度组合。每个组合内条件必须一致。
无条件自动配对且规则全空时合成空消费集合。其他情况须为每个键提供一条有效规则。

成功后宿主保存 `authority()` 和 `programs()` 的完整副本。重导入传
`import_kind::reimport` 和 `previous_import`，显式设置还要传当前配对。自动恢复只复核
已保存的入口，新增入口不会抢占。缺失证据、签名变化、切换来源、同键换绑或增删组合
均返回 `step::resolve` 诊断。迁移由宿主明确确认，工具不写入资产。

`shader_definition` 持有嵌套规则与配对，可在会话结束后用 `rules()` 调用
`project_variant`。定义修订覆盖分析修订、来源、排序后的配对及规则内容和顺序，
不计诊断位置。配对阶段只验证逻辑身份与阶段组合，阶段间布局由后续[联合编译](#program-联合编译)核对。

宿主在创建设备前调用 `shader_tools::compile_slang`，传入逻辑源文件名、Slang 文本、
阶段、入口和 Include Resolver。解析器同步返回文本，缺失时返回空值，不回退到宿主文件系统。
一次编译固定每个逻辑路径的内容，跟踪 include 和 import，诊断保留文件位置。
成功结果同时包含 `spirv` 字序列与 `wgsl` 文本。任一目标失败时返回诊断。

`shader_tools::validate_definition` 检查内存中的 Pass、属性、状态、Program 与离线 Feature
关联。调用方提供定位信息、已解析的目标约束和入口配对。工具不解析资产文件。

[独立构建与复验](../../guides/build.md#宿主着色器工具)。
[编译接口](../../../include/granit/shader_tools/compiler.h)只链接宿主依赖。
以下示例中的 `sources` 保存本次构建允许读取的逻辑路径和文本。

```cpp
namespace tools = granit::shader_tools;
auto shader = tools::compile_slang(
    {"sample.slang", source, tools::stage::fragment},
    [&](std::string_view path) -> std::optional<caors::string> {
      auto it = sources.find(caors::string(path));
      if (it == sources.end()) return std::nullopt;
      return it->second;
    });
if (shader.failed()) return report(shader.error());
// web_check 是本次 WGSL 经 Tint 回译并验证的 SPIR-V 字序列。
auto interface_info = tools::reflect_portable_pair(shader.value().spirv, web_check);
if (interface_info.failed()) return report(interface_info.error());
```

可移植检查针对单入口制品。宿主用 Tint 从实际交付的 WGSL 回译检查用 SPIR-V，
比较入口、阶段、计算工作组、组与绑定、资源种类和 Uniform 字节布局。
单端检查调用 `reflect_portable`。双端核对成功后，`reflect_portable_pair` 返回自持有的
原生名称和布局。锁定的 Tint 有时将整个 Uniform 块回译为单个 `inner` 字段，
以连续 uint4 保存原始字节。此时只能核对块范围和步长，不能证明字段语义相同。
调用方须使用同一次编译的两份目标制品，分别验证顶点槽位和实际绘制结果。

按 `group` 和 `binding` 定位资源，`min_size` 包括 Uniform 尾部填充。字段的 `scalar`
及 `lanes` 描述 32 位标量种类和分量数。`size` 是整段字节数，写入 GPU 成员描述时使用
`element_size()` 和 `alignment()`，并保留 `offset`、`stride`、`count`。
[宿主工具](../../../tools/shader_compiler/main.cpp)将接口与代码打包供
[查看器](../../../examples/model_viewer/viewer.h)使用。业务参数 ID、默认值和资源来源仍由材质指定。

支持多个绑定组、平铺标量、向量、浮点方阵及其一维定长数组、二维颜色纹理和普通采样器。
`matrix.dimension` 为 3 或 4，`matrix.major` 表示 Slang 源矩阵行主序或列主序。
主向量按 `matrix.stride` 跨 16 字节，单元素占 48 或 64 字节，数组元素间距由外层
`stride` 表示。Slang 在 SPIR-V 中转置矩阵类型，源行对应目标列。两端保留字段时
逐项核对主序和步长。Tint 仅保留字节块时，以[非对称矩阵回读](../../../tests/backends/common/reload.inc)
验证实际寻址。
顶点阶段允许只读对象表，元素须由紧排 float4 字段组成。`read_only_storage` 的
`min_size` 是单条记录步长，`fields` 留空。批次负责保证实际索引有效。
计算阶段还允许可写 [RWStructuredBuffer](../../../tests/shader_tools/dynamic.slang)。
块内仅含一个从零偏移开始的运行时数组，元素限紧排的 32 位标量、二或四分量向量。
反射用 count 为零表示运行时长度，size 和 stride 均为单元素字节数。布局最小范围
至少覆盖一个元素。着色器用 GetDimensions 查询有效绑定范围内的完整元素数。
[结构体元素](../../../tests/shader_tools/unsupported.slang)在两个目标都应定位到 `main [0][0]`。

[消费样例](../../../tests/backends/common/lifecycle.cpp)使用同源生成的顶点、片元、无绑定
计算与 Storage 制品，验证颜色、采样、动态偏移、计算回写和绑定范围外的数据。

## 实现方向

CPU library 拥有 shared_byte_buffer，Device cache 独立。编译输入与异步描述拥有实际所需数据。Definition IR 表达 pass/property/variant/state。Interface IR 表达 entry/binding/offset/stride/alignment。通用编译 IR 交给工具链。逻辑接口、物理绑定、buffer layout、代码分别计算身份。哈希相同仍须满足兼容契约。Include 由固定 build session 解析，记录依赖。Gneiss 管理 GUID/CAS/package。Granit 提供领域 codec。候选热重载验证后发布，旧命令保活旧资源。

## 构建计划

宿主用 [`build_session::plan`](../../../include/granit/shader_tools/variant.h) 将一个
已解析的定义、Program 键、完整输入和目标集合组合为只读计划。只支持 `portable`，
可选 SPIR-V、WGSL 或两者。空目标、重复格式及未知配置均失败。

```cpp
namespace st = granit::shader_tools;
st::build_result<st::program_plan> plan_surface(
    st::build_session& session, const st::shader_definition& shader,
    std::span<const st::feature_input> values) {
  st::target_profile targets[] = {{granit::gpu::shader_format::spirv, "portable"},
                                  {granit::gpu::shader_format::wgsl, "portable"}};
  return session.plan(shader, {"surface", values, targets});
}
```

- `key()` 只包含 Program 键和它消费的规范逻辑值。未消费的输入仍须合法。
  `targets()` 按格式排序。两者都借用计划，须先保存返回值。
- 计划将投影宏并入入口所在的条件。同名同值只保留一次，值冲突则拒绝。
  新增宏时重新分析所选模块，复核入口可见性、阶段和签名。读取或分析失败保留原诊断。
- `fingerprint()` 覆盖定义修订、投影、有效宏、重新分析结果、目标集合、Slang 构建标识、
  编译策略版本和可选的宿主工具链摘要。目标输入顺序和会话身份不参与。该摘要只用于核对计划，
  不能证明已生成或验证最终制品。
- `session.owns(plan)` 在创建线程检查会话身份。移动会话转移身份，覆盖或销毁会话后
  仍可读取计划。工作线程用自己的会话在同一输入快照重建计划，核对指纹后再继续。
  请求中的视图只借用到调用返回，跨线程排队前由宿主复制嵌套字符串与数组。

## Program 联合编译

宿主调用 `build_session::open(snapshot, {spirv_val, tint})`，传入可信的验证器绝对路径。
只分析或制定计划可省略工具。调用 `session.compile(plan)` 时，所有目标需要
`spirv-val`，WGSL 还需要 Tint 和可写的系统临时目录。会话同步启动外部工具，
诊断输出继承宿主控制台。工具不可用、计划不属于本会话或任一阶段失败时，不交付部分结果。

[入口特化](../../../include/granit/shader_tools/variant.h)在联合链接前执行。例如片元入口
`fs<let N:int, T : IFloat, let Flip:bool, let Bias:uint>` 可按以下顺序传参。

```cpp
namespace st = granit::shader_tools;
st::generic_argument args[] = {0, st::generic_type::float32, false, 1u};
st::entry_specialization stages[] = {{st::stage::fragment, args}};
auto plan = session.plan(shader, {"default", {}, targets, stages});
```

每个阶段最多提供一次。`plan` 复制实参，拒绝空列表、无关阶段和未知内置类型。
`compile` 检查形参数量和槽位，类型约束由 Slang 检查。支持 `float`、`float2`、
`float3`、`float4`、`int`、`uint` 类型实参，以及 32 位有符号和无符号整数、布尔值。
不传实参时沿用普通入口路径，泛型入口缺参报错。

- 入口在同一个 Slang 会话中联合链接。顶点与片元可来自不同根模块。每个目标分别核对
  顶点位置、片元输入所需的 location、32 位标量或向量类型及插值，拒绝同槽异型绑定
  和组号大于 3 的资源。矩阵、数组和复合的阶段间变量不在首版范围。
- WGSL 原文经 Tint 回译，再用 `spirv-val` 检查。回译可能抹去 Uniform 成员类型，
  因此只请求 WGSL 的顶点加片元组合也会生成临时 SPIR-V 核对字段。该检查增加编译开销，
  临时目标不交付。单目标成功只代表请求的目标通过宿主检查。
- [Program 制品](../../../include/granit/shader_tools/artifact.h)按目标和阶段保存实际入口、
  原始代码和各自的物理反射。WGSL 布局来自回译，可能呈现打包字段。每个目标有独立代码
  摘要，整体指纹再覆盖计划和实际读取的依赖。结果可在会话结束后使用，包含源码依赖，
  不能直接作为运行时分发包。

[独立工具与 Cooker 调用示例](shader-tools-api.md#两条使用路径)。
设备能力预算、实际管线创建和像素结果仍需在目标环境核对。

## Portable 资源预算

`build_session::compile` 对每个目标的实际入口执行检查，WGSL 使用 Tint 回译结果。
超限返回 `step::validate`，诊断指向 Program、目标、入口及相关槽位。任一目标失败，
整次编译不交付制品，也不会写入成功缓存。

| 检查对象 | 当前上限与约束 |
|---|---|
| 图形绑定组 | 组号 0–3，按阶段跨组累计 |
| 每阶段资源 | 12 个 Uniform、4 个 Storage、16 个采样纹理、16 个采样器 |
| 单绑定最小范围 | Uniform 16 KiB，Storage 128 MiB，包含反射给出的填充 |
| 顶点输入 | 位置 0–15，32 位浮点标量或向量，同一位置只使用一次 |
| 计算资源 | 当前计算管线只接受第零组缓冲区 |
| 工作组局部大小 | X、Y、Z 各为 1–128、1–128、1–64，乘积最多 128 |
| 工作组共享存储 | 共 16 KiB，按自然对齐计算，每个独立变量按 16 字节向上取整 |

共享存储检查支持普通 32 位整型、浮点、向量、矩阵、固定数组和结构体。
显式工作组存储布局或无法静态确定大小的变量会被拒绝。工作组局部大小与每次
Dispatch 的工作组数量是两个不同限制。

只持有单阶段反射时可直接调用
[validate_portable_budget](../../../include/granit/shader_tools/reflection.h)，
检查组号、资源数量、最小范围与工作组尺寸。顶点输入和共享存储还需要实际模块，
由 Program 联合编译检查。反射中的最小范围无法证明实际绑定的字节范围合法。

设备创建后可[预检静态绑定](../gpu/binding-pipeline.md#设备绑定预检)。
动态偏移与对齐、实际资源大小、顶点流和附件格式仍由运行时根据最终描述检查。

## 按 Program 投影离线 Feature

宿主先选择 Program，再调用 `project_variant`。Pass 通过 `pass_definition::program`
引用程序，取代原来的 Pass 变体名列表。一个 Shader 定义只声明一次离线 Feature 的
`caors::guid`、供值来源、合法逻辑值到整数宏的映射，以及可选默认值。
程序用局部名称引用这些声明。完整样例见[宿主测试](../../../tests/shader_tools/host.cpp)
和[叶片着色器](../../../tests/shader_tools/leaf.slang)。

```cpp
namespace tools = granit::shader_tools;
tools::feature_input values[] = {
    {alpha_id, tools::feature_source::material, masked ? 1u : 0u, "leaf.alphaMode"},
    {detail_id, tools::feature_source::material, detail ? 1u : 0u, "leaf.detail"}};
auto choice = tools::project_variant(desc, {"depth", "leaf.depth"}, values);
if (choice.failed()) return report(choice.error());
auto depth = tools::compile_slang(
    {"leaf.slang", source, tools::stage::fragment, "depth", choice.value().macros}, resolve);
```

- `exact` 声明准确的消费集合，允许显式空集合。`conservative` 声明经调用方确认完整的
  保守集合，所列维度全部保留。未知范围、重复 GUID、未知引用及同一程序内的宏冲突
  阻止投影。不可从一次编译中某个字段未使用推断它永远无关。
- 显式输入在当前 Shader 范围内校验来源、唯一性和值域。只对选中程序消费的维度
  补默认值，缺失必填输入时报错。选择结果独立持有逻辑键和宏。
- 同一 Shader 内的逻辑键由程序键和按 GUID 排序的逻辑值组成。宏编码独立传入 Slang。
  构建缓存还须区分 Shader、目标、实际宏、入口、工具版本、选项及依赖。
  逻辑键相同不足以复用编译制品或设备管线。
- 叶片样例中 Detail 只影响颜色，AlphaTest 影响颜色、深度和阴影，阈值仍是普通参数。
  宿主调用方按键去重。当前只投影已确认的离线整数宏，不推导业务值、
  设备支持范围、管线特化或运行时选择。

## Program 增量编译

一次性构建继续使用 `session.compile(plan)`。需要多次构建时，每个 Cooker 工作线程
保留一个 [program_cache](../../../include/granit/shader_tools/cache.h)。容量按完整 Program
制品数量计算。命中会跳过 Slang 联合编译、目标反射及外部验证器执行。

```cpp
namespace st = granit::shader_tools;
st::program_cache cache(64);
// 每次烘焙都用当前会话重新制定计划。
auto planned = plan_surface(session, shader, values);
if (planned.failed()) return report(planned.error());
auto built = cache.compile(session, planned.value());
if (built.failed()) return report(built.error());
auto artifact = built.value().artifact; // shared_ptr<const program_artifact>
bool reused = built.value().reused;
```

- 默认只复用创建计划的会话内的结果。跨会话复用时，规划端和工作线程都调用
  `build_session::open(snapshot, {spirv_val, tint, toolchain_digest})`，传入宿主核实的
  工具链 SHA-256 摘要。摘要须涵盖编译器、验证器及策略，工具在会话期间固定。
  缓存检查所需验证器路径与文件存在性，不自行计算二进制摘要。
- 即使计划指纹相同，也必须传入当前会话重建的计划。命中前重新读取编译时查询的每条路径，
  包含未找到的路径。若同一修订返回不同内容或读取失败，返回 `step::read`，
  不回退到旧制品。修改输入后应更新快照修订、重新分析并制定计划。
- 成功后按最近使用顺序淘汰。容量为零时每次编译。外部持有的只读制品可跨会话使用，
  失败不会覆盖旧快照。持久化、资产归属和批次发布由宿主管理。
- 入口泛型实参按规范化的入口顺序、实参个数、种类和值写入 v4 计划指纹。之前冻结的计划需重新生成，逻辑变体键不变。

## 宿主增量编译

在同一宿主线程和固定工具链下，跨多次构建保留 `slang_cache`。
下面沿用[程序投影](#按-program-投影离线-feature)的输入，`toolchain` 是调用方核对过的
工具链 SHA-256 摘要。

```cpp
tools::slang_cache cache(64);
// 每次重建时重新投影，复用同一 cache。
auto result = cache.compile(
    {"leaf.slang", source, tools::stage::fragment, "depth", choice.value().macros}, resolve);
if (result.failed()) return report(result.error());
auto snapshot = result.value().build;
auto digest = snapshot->input_digest(toolchain);
if (digest.failed()) return report(digest.error());
// snapshot->shader.spirv 和 snapshot->shader.includes 随快照保活。
```

- 路径、入口、阶段和按名称排序的整数宏定位一个变体。命中前逐字节核对主源码和历史
  include。未读取的条件分支文件不参与。已读内容在复核和编译之间共享，每条路径只查询一次。
  `reused` 为真表示未调用 Slang。直接调用 `compile_slang` 仍逐次编译。
- 同一变体保留最近一次成功构建。失败返回诊断，调用方可保留上一个已发布快照。
  容量按变体数限制，超限时先淘汰最久未使用的项。外部快照不计入容量，零容量禁用复用。
  工具链或解析策略变化时更换缓存。解析器应返回确定内容，不可重入同一缓存。
- `input_digest` 覆盖工具链摘要、Slang 编译策略、阶段、入口、源路径和正文、实际宏及依赖
  路径和正文。Gneiss 组合资产身份、目标和交付策略后管理持久化缓存。
  此摘要只描述成功构建的输入，不能代替下一次命中前的依赖复核。
- 设备管线复用遵循[创建与缓存职责](../gpu/binding-pipeline.md#基础创建与缓存职责)。
  只改普通参数或兼容纹理时，已有管线仍可复用。调用方需持有管线，设备缓存只保留弱引用。

## Slang 专题 v0.59

宿主前端已切换到 Slang。v0.280 的导入和编译调用见
[Shader Tools 公共 API 与接入边界](shader-tools-api.md)。材质、泛型特化和资产重载的验证范围见
[专项验收](../../records/slang.md#slang-专题-v059-范围索引)。

### 调用方契约草案

1. 宿主在一次构建会话中提供逻辑路径、受控读取器、目标和编译策略。
   同时跟踪 include 与 import，返回可定位的诊断、完整依赖及每个入口的产物。
   普通函数库无需引擎注解。编译过程不创建设备，交付包不携带编译器。
2. Gneiss 管理 AF04–06 的资产身份、引用、烘焙和重载。Granit 接收已解析的定义、
   Program、参数与资源映射。反射描述实际目标布局，业务参数身份独立于物理槽位。
3. 调用方先按绘制用途选 Program，再投影该 Program 消费的 Feature。
   例如开启 Detail 只改变颜色键，切换 AlphaTest 影响颜色、深度和阴影。
   修改阈值只更新数据。三个用途使用同一覆盖判定。逻辑键与代码、Pipeline 身份分开。
4. CPU 材质可离线编辑。显式覆盖即使等于默认值也要保留，清除后跟随基值。
   一批标量和纹理修改共同校验，跨设备混用整批拒绝。一个实例可服务同设备多个视图，
   多设备各用独立实例。准备完成时复核修订和设备，过期或失败候选不能替换已发布版本。
5. 资源调用样例需验证两个材质从同一个左值 View 建立持续选择，随后释放调用方所有者。
   分别检查新依赖、已选资源与已提交命令的寿命。普通失效 Ref 不可重新绑定。
   具体调用见[持续资源选择](material.md#持续资源选择)。

### 使用侧评审

| 调用场景 | 现有接口边界 | 使用约束与验证 |
|---|---|---|
| 同一 Program 同时交付两端 | `build_session::plan` 选择入口和目标，`compile` 联合构建，`program_cache` 复用结果 | [宿主](shader-tools-api.md#两条使用路径)用 `build_library` 保留阶段配对，设备侧用 `find_program` 精确选择 |
| 编辑材质后撤销局部覆盖 | [数值覆盖](material.md#123126-从参数到-uniform)和[持续资源选择](material.md#持续资源选择)支持查询和清除 | 上层自行维护资产与局部覆盖的关联 |
| 同时切换阈值和贴图 | `edit` 批量提交数值和资源，同族迁移按参数 ID 和类型保留资源 | [多个 Program 共用参数](material.md#多个-program-共用一份材质参数)，离线 Feature 按 Program 投影 |
| 多视图分批 | `geometry_input::first` 指向顶点或索引，后端固定首实例为零 | 保持首实例为零。按每个视图的可见顺序打包对象表，绑定起点承担基址，着色器只用批内序号 |
| 深度与阴影覆盖 | [纯深度通道](../gpu/binding-pipeline.md#152-深度附件)支持无颜色输出的片元入口 | 保持标准阴影的编码与接收路径，[共用裁剪规则](material.md#alpha-mask-与纯深度绘制) |

例如调用方为两个视图准备同一份叶片材质，先将阈值与纹理作为一次编辑提交。
准备期间两个视图仍可取旧快照。若第二次编辑先完成，第一次结果不得覆盖它。
只修改阈值时应保留纹理、复用 Program 键，并使颜色、深度和阴影同步采用新阈值。
[双端绘制测试](../../records/shader-tools.md#跨-program-材质映射与管线复用)已逐轮核对三个用途的像素和管线复用。
[场景重载](../../records/slang.md#着色器更新和设备重建)单独验证，未覆盖编辑器资产工作流。

## GSH02–09、30–34 与 GSL01–08 的最小依赖

| 入口 | 需要 | 不应成为前置依赖 |
|---|---|---|
| 033–038 创建模块、布局与 Pipeline | 目标代码、明确入口与阶段、显式绑定描述、设备限制和固定状态 | 源语言前端、运行时编译工具链、完整 Reflection Builder、Material 或 Graph |
| 046–048 离屏验收 | 可追溯的最小 SPIR-V 与 WGSL 样例、显式布局、已知输入及读回期望 | M4 的 Library、预热、缓存、Definition IR 或高级传输池 |
| 086–090 工具链验收 | 同一逻辑输入、实际目标生成、入口反射与真实设备验证 | Native WebGPU Runtime 或目标设备上运行的宿主工具 |

建议将最小样例随测试提供或在独立宿主步骤生成，记录源文件、工具版本、选项与摘要。Native 构建工具可以产出 WGSL，Emscripten 目标只消费目标内容。显式描述与反射生成的布局应经过同一兼容性检查。前期样例验证模块消费，不能替代正式工具链的双目标生成与运行验收。

区分源语言、宿主工具与交付格式。宿主工具可离线翻译和校验 WGSL。比较两个目标的逻辑接口、入口、资源种类、可见阶段与数据读写结果。物理位置允许合法重映射，必须能追踪到实际布局。

构建键要能区分目标格式、Profile、入口、变体、编译选项、工具版本和实际依赖。代码改变但接口相同时，可重新核对布局兼容性，不能沿用旧代码创建的 Pipeline。见[Binding 与 Pipeline](../gpu/binding-pipeline.md)。
