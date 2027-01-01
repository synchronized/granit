<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Shader Tools 会话与制品

宿主使用 `GranitShaderTools` 包和 `granit::shader_tools` 目标。输入为 Slang 源码，
可生成 SPIR-V、WGSL 或两者。构建不需要创建设备。安装见[工具链配置](../guides/build.md#宿主着色器工具)，
完整调用见[独立示例](../../examples/shader_program/README.md)。

`resource_layout::sampling` 区分二维、数组、Cube、二维深度与比较采样器。
比较采样根据实际采样指令关联资源，混用普通和比较采样或无法解析配对会失败。
[混合入口](../../tests/shader_tools/sample_views.slang)演示了三种采样路径。
带物理字段的阶段使用 GRSH v5，记录标量类型和分量数。其余阶段有扩展采样时
使用 v4，否则使用 v2。沿用 GRSL v1 目录，运行库可读 v2 至 v5。
材质适配见[离线材质布局](rendering.md#离线材质布局)。

## 编译目标与阶段

[target_profile](../../include/granit/shader_tools/target.h) 的 `format` 与代码视图共用
[gpu::shader_format](../../include/granit/gpu/shader/format.h)。用 `spirv` 或 `wgsl` 请求输出，
`invalid` 表示空代码视图的格式，不能作为编译目标。
运行库用 `library.find(name)` 选择当前设备格式，也可用 `library.find(name, format)` 检查指定制品。

`compile_input`、`slang_build` 和 `portable_interface` 的 `execution` 表示入口阶段。
工具的 `resource_layout::kind` 与 GPU 的 `shader_binding::kind` 共用
[gpu::binding_kind](../../include/granit/gpu/shader/binding.h)。常量缓冲区使用 `uniform_buffer`，
可写存储缓冲区使用 `storage_buffer`，只读存储缓冲区使用 `read_only_storage`。

`shader_tools::stage` 与 [gpu::shader_stage](../../include/granit/gpu/shader/stage.h) 是同一类型。
单个入口使用一个阶段。绑定可见性使用 `gpu::shader_stage_flags`，可直接传入单阶段或
`stage::vertex | stage::fragment`。枚举值不能用作连续数组下标或文件编号。

## 会话与错误

[build_session::open](../../include/granit/shader_tools/source.h) 接收 `source_snapshot` 和验证工具。
在创建线程同步使用会话。读取器通过引用捕获的对象须活到会话结束。
同一修订中，文件内容和缺失路径都要稳定。读取成功但值为空表示缺失，读取失败则停止构建。

`build_result<T>` 的错误为 `build_error`。先用 `where` 区分读取、分析、解析、计划、
编译和验证，再读取 `detail.location`、`detail.message` 和 `condition`。更换输入时建立新快照
和会话，不能用新会话编译旧计划。

## 选择构建入口

只有无条件、自动初次配对的 `default` Program 时，直接调用 `compile_program(roots, targets)`。
包含 [artifact.h](../../include/granit/shader_tools/artifact.h) 可取得完整返回类型。
需要重新导入、选择入口、特化或缓存时，用下表的分步接口。

| 操作 | 输入约束与返回值 |
|---|---|
| `analyze` | 空条件列表按无宏分析一次。任一模块失败不返回部分目录 |
| `resolve` | [导入请求](../../include/granit/shader_tools/program.h)只借用至返回。首次不传 `previous`，重导入必须提供 |
| `plan` | 用 [program_request](../../include/granit/shader_tools/variant.h) 选择 Program、目标和特化。移动、赋值或销毁计划会使其借用视图失效 |
| `compile` | 仅接受本会话的计划。全部请求目标验证成功后才交付完整制品 |

`shader_definition` 副本共享只读存储。保存 `programs()` 或 `rules()` 的视图时保留至少一份定义。
`program_plan` 数据可独立持有，编译权限仍属于原会话，移动会话会转移这份身份。

## 缓存与运行库交接

[program_cache](../../include/granit/shader_tools/cache.h) 由宿主线程独占，调用
`compile(session, plan)` 后检查 `reused`。容量为零时始终编译。缓存不保活会话或读取器，
淘汰不影响已经返回的制品快照。

`request_fingerprint()` 标识规范化入口、特化、变体、目标和工具链。
`fingerprint()` 还包含计划的分析快照。跨会话需要锁定验证器修订。
缓存按 `program_artifact::lookups` 的首次查询顺序复核文件摘要和未命中的路径。
新快照只改无关文件时可复用。同一计划读到不一致内容则报错，须重新分析。
制品摘要覆盖实际读取记录与生成的目标，不能用逻辑变体键代替。

宿主可通过 `validation_tools::spirv_opt` 指定优化器绝对路径，默认留空。
跨会话复用时将优化器版本和策略纳入 `revision`，切换工具或策略后创建新会话。
WGSL 回译及仅用于核对布局的 SPIR-V 保持原样。命令行示例见[构建指南](../guides/build.md#着色器编译命令)。

`compile_batch(session, shader, requests, options)` 接受显式请求或各轴候选值。
无轴时每个请求构建一次，有空轴时该请求产生零项。总量默认限制为 1024，
先校验展开量再运行。按输入顺序返回请求索引与展开序号，最后一轴变化最快。
回调可跳过或停止，停止后尚未处理的项标为取消。单项诊断不阻塞其余请求。
同批相同计划共享制品，容量为零也能去重。示例见[变体归档测试](../../tests/shader_tools/archive_inputs.inc)。

单入口工具另见 [compiler.h](../../include/granit/shader_tools/compiler.h)。

`program_artifact` 持有目标代码、布局和读取的源码。按目标格式和阶段选择入口，
通过左值 `entry_artifact::arguments()` 取得按形参顺序保存的编译期泛型实参。
无泛型时返回空视图，移动、赋值或销毁入口后不再使用该视图。
即使 `variant_key` 相同，不同实参也可能产生不同代码，不能仅凭变体键去重。
运行时管线特化声明另见 `constants`。

用 `encode_stage` 将未修改的成功入口编码为运行库制品。宿主指定逻辑名称，
运行库通过 [shader_library::load_encoded](../../include/granit/gpu/shader_library.h) 整批加载。
只接受可信工具生成的制品，摘要校验不能证明来源。`find` 未命中返回空指针，
命中结果借用至最后一份库快照释放。

同一进程同时使用 GPU 时，可在成功编译后选取当前目标的
[entry_artifact](../../include/granit/shader_tools/artifact.h)，直接调用
`device.request_shader_module(entry.code_view())`。只借用代码到请求返回，创建模块无需编码。
`specialization_constant::view()` 借用名称。两个视图均要求原对象保持有效且未被修改，
不能从临时对象取得。导出编译结果时将原来的 `entry.code` 字段访问改为 `entry.code()`。
返回值是只读引用，失效条件与 `code_view()` 相同。载荷由编译器写入。
宿主工具包自带必需的 GPU 值类型头，调用设备仍需链接 `granit::gpu`。

参见[配对测试](../../tests/shader_tools/discovery.inc)、
[跨会话及编码测试](../../tests/shader_tools/artifacts.inc)和[缓存测试](../../tests/shader_tools/program_cache.inc)。

## 程序库交付

`standard` 命令在一次构建中按目标格式和完整代码复用成功的外部校验。
SPIR-V 复用验证结果，WGSL 还复用 Tint 转换后已验证的 SPIR-V。
每个程序仍独立计算摘要、检查反射、绑定与阶段接口。缓存随本次构建结束释放，
不写入归档。自定义 `compile` 命令与公开的 `build_session::compile` 仍逐次校验。

[宿主归档 API](../../include/granit/shader_tools/library.h) 接受 `portable` 编译结果。
`library_input` 借用程序及名称至 `build_library` 返回。收集程序时先完成容器扩容，再建立引用。
例如只交付 WebGPU，`compiled` 为已成功编译的 `program_artifact`。

```cpp
shader_tools::library_input inputs[] = {{"material", compiled}};
gpu::shader_format formats[] = {gpu::shader_format::wgsl};
auto archive = shader_tools::build_library(inputs, formats);
if (archive.failed()) return report(archive.error());
auto file = shader_tools::encode_library(archive.value());
if (file.failed()) return report(file.error());
```

- 只交付 Vulkan 时指定 `spirv`。双端时同时传两种格式。所有程序都须包含请求目标。
  重复程序键、冲突别名、缺失目标均导致整批失败。`inspect_library` 可离线核对目录、引用及摘要。
- 运行时要求归档包含[当前构建目标](gpu.md#选择着色器)。跨目标诊断用下方的离线读取器。
- 单文件用 `gpu::shader_library::load_archive(file.value())`。分块时由调用方准备
  `caors::vector<std::span<const std::byte>> views;`，传入
  `gpu::shader_library::load_parts(archive.value().view(views))`。视图列表、目录和各块均须
  保持有效至加载返回。外部容器也可直接传入 `{directory, blocks}`。
- 运行时用 `find_program(shader, program, selection)` 精确查询当前目标。无 Feature 和入口泛型时
  可省略最后一项。其他情况由宿主保存 `selection_key(compiled)` 返回的字节供查询。
  命中后可直接交给[材质模板](rendering.md#程序与材质)，未命中返回空程序。
  阶段别名可选，`find("mesh")` 返回当前平台顶点的借用指针，未命中返回空指针。
- 仅加载可信编译链产物。目录检查不执行设备验证。旧版整库和旧 `standard.h` 需重新生成。
  文件格式及限制见[归档设计](../design/rendering/shader-library.md)。

### 离线读取阶段

只需目录时使用 `inspect_library`。需要逐阶段核对代码或物理布局时，使用
`library_reader`，只链接 `granit::shader_tools`。以下示例沿用上面的文件和编译结果。

```cpp
auto reader = shader_tools::library_reader::load(file.value());
if (reader.failed()) return report(reader.error());
auto key = shader_tools::selection_key(compiled);
if (key.failed()) return report(key.error());
auto fragment = reader.value().find(
    {"material", compiled.key.program, gpu::shader_format::wgsl, key.value()},
    gpu::shader_stage::fragment);
if (fragment) {
  inspect(fragment->reflection, fragment->code);
}
```

加载时复制文件并校验全部摘要，每个唯一阶段只解析一次。任一阶段反射非法会拒绝整库。
查询精确匹配 Shader、Program、格式、选择键和阶段，缺失返回空，不会改选其他目标。
`artifact` 包含完整 GRSH，`code` 仅含其中的目标字节，SPIR-V 使用小端序且不保证字对齐。
反射和字节视图借用至最后一个共享该归档的读取器释放。原始文件可在加载后释放。
离线检查不验证目标代码的设备可执行性。
