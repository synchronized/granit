<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Shader Tools 公共 API 与接入边界

**已提供源码分析、配对、计划、Program 联合编译与可选缓存。** 评审重点是独立应用能否直接构建一个 Program，
以及 Gneiss 能否在导入时保存选择、在烘焙时按冻结的请求构建。今天可用的接口见
[宿主编译与定义](shader.md#宿主编译与定义)和[安装指南](../../guides/build.md#宿主着色器工具)。

依据为 v0.280 的 Shader Foundation §1–5、§8，Render 的「从源码到绘制的 C++ 边界」，
Resource 的 AF04–06 和 Asset Pipeline 的 APC31、IBC06–07、41。沿用项目已选的
Slang 前端和 Caors 类型。下文区分已安装接口、候选能力和宿主侧接入示意。

## 调用方先看这里

| 调用方 | 给 Granit 的输入 | 从 Granit 取走的结果 |
|---|---|---|
| 独立工具 | 源文件、受控读取器、目标集合 | 已验证的各阶段代码和布局，可在会话结束后使用 |
| Gneiss 导入器 | 模块根、条件环境、历史选择、显式关联 | 声明、依赖、可保存的 Program 配对及冲突诊断 |
| Gneiss Cooker | 已确认的逻辑定义、各用途需求、能力与策略 | 规范变体键、构建指纹、逐目标制品、实际依赖 |
| 游戏或浏览器 | 已交付的目标代码、反射与材质数据 | 走现有 [GPU 制品库](../../../include/granit/gpu/shader_library.h) |

已选定一层同步 `build_session`。一次打开固定一份读取环境，调用者可在多次分析和
构建间复用。单独的 `compiler` 对象目前没有独立的配置或寿命需求。逐入口自由函数
适合编译小样例，但无法让调用方确定多个入口看到的是同一版依赖。
宿主内部可以按条件和目标新建多个 Slang 会话，公共会话不暴露任何 Slang 句柄。

## 宿主公共头文件

独立消费者链接 `granit::shader_tools`。从[可运行示例](../../../examples/shader_program/README.md)
开始时包含 `artifact.h` 即可。下表列出[安装目标](../../../src/shader_tools/CMakeLists.txt)中的职责。

| 公共头 | 声明和使用边界 |
|---|---|
| [source.h](../../../include/granit/shader_tools/source.h) | `diagnostic`、`build_error`、`build_result`、读取器、源码清单和 `build_session` |
| [definition.h](../../../include/granit/shader_tools/definition.h) | 逻辑规则与 Feature 域，不依赖源码发现 |
| [program.h](../../../include/granit/shader_tools/program.h) | 导入请求、配对来源、历史选择与解析后的 `shader_definition` |
| [target.h](../../../include/granit/shader_tools/target.h) | 编译目标配置 |
| [variant.h](../../../include/granit/shader_tools/variant.h) | 变体投影、`program_request` 和 `program_plan` |
| [reflection.h](../../../include/granit/shader_tools/reflection.h) | 物理布局、可移植接口与跨目标核对 |
| [artifact.h](../../../include/granit/shader_tools/artifact.h) | 完整的 `program_artifact`、各目标阶段和 `encode_stage` |
| [cache.h](../../../include/granit/shader_tools/cache.h) | 可选的线程私有 `program_cache`，不保活会话，不写磁盘 |
| [compiler.h](../../../include/granit/shader_tools/compiler.h) | 聚合上述入口，另提供单入口 `compile_slang` 和 `slang_cache` |

`source.h` 中部分返回类型只有前置声明。调用相应操作时需包含定义结果的头文件。
Slang、验证器和 SPIR-V 解析实现留在宿主。

## 源码与 Program

实际声明由[宿主公共入口](../../../include/granit/shader_tools/compiler.h)聚合，
读取器、条件、声明与目录以[源码接口](../../../include/granit/shader_tools/source.h)为准。
完整依赖链和结构化目标诊断仍是后续设计。

`analyze` 只枚举指定的有限条件集。空集表示一次无宏分析，显式条件键须非空且唯一。
按条件记录声明和实际依赖。不能跨互斥条件拼凑配对，计划须核对实际编码下的入口。
普通函数库允许零入口。未标注阶段的函数由显式路径指定模块、名称和阶段，编译器复核。
锁定 SDK 的 `IModule::getDefinedEntryPointCount` 与 `findAndCheckEntryPoint` 可分别
支持枚举和检查。跨模块条件覆盖及重载定位仍需实测。

### 配对来源与重导入

`kind` 由宿主根据资产历史决定，不能根据缓存是否命中推断。首次导入要求
`previous` 为空，已有 Program 的重导入要求提供上次成功保存的完整表。
当前 [Program 接口](../../../include/granit/shader_tools/program.h) 用 `previous_import`
一并传递上次来源与配对。只有 `settings` 来源允许传非空设置表。
源码内的组合声明仍为候选，接入后必须拒绝设置与源码同时声明配对。

| 配对来源 | 首次导入 | 重导入 |
|---|---|---|
| `automatic` | 唯一顶点加唯一片元或单个计算入口，生成局部键 `default` | 按原配对逐项复核，新增入口不参与竞争 |
| `settings` | 校验显式设置表 | 校验当前设置并与历史表比较 |
| `source`（候选） | 解析并校验源码组合声明 | 重新解析源码并与历史表比较 |

历史表是连续性证据。按区分大小写的 Program 键、阶段、模块、函数、签名和条件键
比较，忽略行号、函数体和目标槽位。旧入口消失、歧义、同键换绑或历史缺失时失败。
新增、删除组合或切换来源须由宿主显式确认迁移，再按新基线解析，成功前保留原证据。
切换唯一 `default` 程序的来源可用 `session.migrate_pairing(catalog, previous,
settings, request, baseline)`。自动转显式传入已确认的设置，反向传空并重验唯一性。
`previous` 是上次定义，`baseline` 是同一变体的成功制品。保留原规则，重新编译后
严格核对依赖路径与文本、阶段、泛型实参、特化项、目标、布局和代码。依赖变化先重导入，
不在切换来源时同时替换实现。宿主对所有拟保留的变体逐一核对，全部成功再提交。
多程序、纯深度或改键不能直接切回自动配对。

宿主将来源和 `programs()` 深拷贝到候选记录，并单独保存输入修订用于过期检查。

- 同一 Shader 中一个顶点、两个可用片元须显式配对。多个 Program 可共享顶点入口。
  纯深度路径须显式指定，计算入口独占一个组合。Program 无独立文件、资产 GUID、
  GPU 所有者或释放操作。
- `rules` 借用现有 Definition IR 中的 Feature、消费集合及可选的 Pass 关联。
  以区分大小写的局部键连接 `program_definition` 与入口表。缺少、重复、孤立或冲突的
  关联均失败。无条件自动组合且无规则时可由工具合成已知空消费集合。
  只有简单无条件样例允许这样推导，未知消费不能默认为空。
  模板的默认资产、公开参数 ID 和渲染状态归模板，不能从目标槽位反推。

### 计划、结果与会话

已提供的请求、目标和只读计划见[变体接口](../../../include/granit/shader_tools/variant.h)，
调用约束见[构建计划](shader.md#构建计划)。下例继续使用这些类型。

[制品接口](../../../include/granit/shader_tools/artifact.h)给出逐目标、逐入口的数据结构。
[阶段编码和运行库加载](shader.md#从-program-到运行库)仅传递 GPU 消费所需的代码和反射。
当前支持范围和验证工具见[联合编译](shader.md#program-联合编译)。

`profile` 是宿主工具已知的能力配置标识。首个配置为 [portable](shader.md#portable-资源预算)，分别约束 Vulkan
和浏览器 WebGPU。未知标识、重复目标、空目标或超预算须报告错误。不能根据宿主平台
改变 Shader。按 v0.280 §8 核对四组资源、每阶段上限及对齐等联合限制，运行时仍核对
实际设备授予的能力。能力配置扩展和 Native Extended 不在本轮定稿。

`plan` 校验完整输入，再按 Program 投影离线维度。按 GUID 排序用于逻辑键，编译供值
遵循真实形参顺序。缺值、零、false 分开处理。宏、泛型和链接常量是可选编码方式。
整数宏继续用于 feature 投影。宿主通过 `program_request::specializations` 按阶段
提供入口的有序实参。`generic_type` 限定内置类型，值实参区分 int、uint 和 bool。
计划复制实参并按入口顺序计入物理指纹。编译时按 Slang 声明核对数量、类型与约束。
本轮不接收任意源码表达式或模块级特化。
Pipeline 创建时的特化值、运行时阈值不混入离线键。

`compile` 按目标联合验证入口、插值、位置、绑定种类、可见阶段及缓冲布局。
同一槽位冲突时报告双方入口，不能按声明顺序覆盖。按实际目标记录入口名与布局，
允许有证据的目标重映射。SPIR-V 用字序列，WGSL 用文本，格式与载荷不一致即失败。
验证器由宿主适配，调用方不拼 Tint 命令。不能单凭回译块大小推断业务字段一致。验证依赖缺失时返回诊断。
所有请求目标通过后才返回结果。单目标请求不能声称已通过双端验收。

## 两条使用路径

以下示例使用已安装的公共接口，Gneiss 调度部分为接入示意。为方便评审，例子显式传播失败。宿主提供读取器和可用的
验证环境。独立应用只传一个含唯一图形组合的根模块，无需创建 Device 或资产数据库。

```cpp
#include <granit/shader_tools/compiler.h>
namespace st = granit::shader_tools;

st::build_result<st::program_artifact> build_triangle(
    st::source_snapshot snapshot, st::validation_tools tools) {
  auto session = st::build_session::open(std::move(snapshot), std::move(tools));
  if (session.failed()) return caors::unexpected{session.error()};
  std::string_view roots[] = {"triangle.slang"};
  auto catalog = session.value().analyze(roots);
  if (catalog.failed()) return caors::unexpected{catalog.error()};
  st::import_request first{st::import_kind::initial, st::pairing_source::automatic, {}, {}, {}};
  auto shader = session.value().resolve(catalog.value(), first);
  if (shader.failed()) return caors::unexpected{shader.error()};
  st::target_profile both[] = {{granit::gpu::shader_format::spirv, "portable"},
                               {granit::gpu::shader_format::wgsl, "portable"}};
  auto plan = session.value().plan(shader.value(), {"default", {}, both});
  if (plan.failed()) return caors::unexpected{plan.error()};
  return session.value().compile(plan.value());
}

// 返回值借用 artifact。按格式和阶段查找，不依赖两个数组的排列顺序。
const st::entry_artifact* lookup(const st::program_artifact& artifact,
                                 granit::gpu::shader_format format, st::stage execution) {
  for (const auto& output : artifact.targets)
    if (output.profile.format == format)
      for (const auto& entry : output.entries)
        if (entry.source.execution == execution) return &entry;
  return nullptr;
}
const st::entry_artifact* lookup(const st::program_artifact&&,
                                 granit::gpu::shader_format, st::stage) = delete;
```

Gneiss 先将 `vs_main` 与 `fs_surface`、`fs_id` 配成 `surface` 和 `picking`。
导入器从配置恢复两个组合，成功后向已有 Sidecar 候选提交提供选择证据。
Cooker 可以在另一会话按同一输入重建定义。下面的 `requests` 已由调用方收集，
每项包含一个用途的完整输入。先生成全部计划，再由 Cooker 去重、核预算并冻结。

```cpp
// 三个声明已在目录中唯一定位。首次确认后，宿主保存这两条配对。
caors::vector<st::program_selection> select_programs(
    st::entry_ref vs_main, st::entry_ref fs_surface, st::entry_ref fs_id) {
  return {{"surface", {vs_main, fs_surface}}, {"picking", {vs_main, fs_id}}};
}

st::build_result<st::shader_definition> restore_shader(
    st::build_session& session, const st::source_catalog& catalog,
    std::span<const st::program_selection> settings,
    std::span<const st::program_selection> saved, st::definition rules) {
  return session.resolve(catalog, {st::import_kind::reimport, st::pairing_source::settings,
                                   settings, st::previous_import{st::pairing_source::settings, saved}, rules});
}

st::build_result<caors::vector<st::program_plan>> plan_shader(
    st::build_session& session, const st::shader_definition& shader,
    std::span<const st::program_request> requests) {
  caors::vector<st::program_plan> plans;
  for (const auto& request : requests) {
    auto next = session.plan(shader, request);
    if (next.failed()) return caors::unexpected{next.error()};
    plans.push_back(std::move(next.value()));
  }
  return plans;
}

// 以下是 Cooker 自己的队列数据。入队时复制每个 location，出队后再借用。
struct frozen_input {
  caors::guid guid;
  st::feature_source source;
  std::uint32_t value;
  caors::string location;
};
struct frozen_request {
  caors::string program;
  caors::vector<frozen_input> inputs;
  caors::vector<st::target_profile> targets;
  caors::sha256_digest expected;
};

// 工作线程已在同一输入快照上打开自己的会话并恢复定义。
using artifact_ptr = std::shared_ptr<const st::program_artifact>;
st::build_result<caors::vector<artifact_ptr>> cook_shader(
    st::program_cache& cache,
    st::build_session& session, const st::shader_definition& shader,
    std::span<const frozen_request> frozen) {
  caors::vector<st::program_plan> plans;
  for (const auto& item : frozen) {
    caors::vector<st::feature_input> inputs;
    for (const auto& f : item.inputs)
      inputs.push_back({f.guid, f.source, f.value, f.location});
    auto next = session.plan(shader, {item.program, inputs, item.targets});
    if (next.failed()) return caors::unexpected{next.error()};
    if (next.value().fingerprint() != item.expected)
      return caors::unexpected{st::build_error{
          st::step::plan, {item.program, "冻结计划已过期"}, {}}};
    plans.push_back(std::move(next.value()));
  }
  caors::vector<artifact_ptr> candidate;
  for (const auto& plan : plans) {
    auto built = cache.compile(session, plan);
    if (built.failed()) return caors::unexpected{built.error()};
    candidate.push_back(std::move(built.value().artifact));
  }
  return candidate;
}
```

Gneiss 按目标、Shader 身份、Program 键和规范变体键去重，保留各请求来源。
去重后按最终目标集合重新计划，将指纹写入 `expected`。批次另持有输入快照、
条件、设置、历史证据和规则的自有副本。不能直接排队 `program_request` 或
`definition`，复制外层结构仍会借用内部字符串和数组。
仅当计划指纹兼容时才能共用物理结果。按目标和交付单元检查实际制品闭包，
再生成绑定计划和材质数据。提交前复核源、设置、资产和请求代。过期或失败时丢弃
整批候选，保留旧版本。Granit 不写 Sidecar，不拥有 Gneiss 的 CAS、发布或回滚事务。

## 寿命、失败和缓存

- 会话只移、同步、限一个宿主线程。会话持有读取器，回调不得重入同一会话，
  外部引用捕获由宿主保证有效。读取器必须绑定到 `source_snapshot::revision` 标识的
  不可变逻辑文件集合，覆盖存在与缺失的路径。独立工具可用只读内存表，Cooker 可用
  版本化输入。仅逐路径记忆第一次读取无法防止两次读取之间文件变化造成版本混用。
  无法读取指定版本时失败。空可选值表示未找到，空字符串表示存在的空文件。
  读取错误停止解析。
  不得回退到任意本机路径。修改源码后开启新会话。
- 除 `open` 移入快照，其余请求中的视图只借用到调用返回。目录、定义、计划、
  结果和错误均自持有，不能保留调用方指针或 Slang 对象。定义和计划是只读快照，
  可跨线程传递。目录和定义返回的视图、计划的键引用与目标视图仅从左值取得，
  在拥有者被移动、赋值或销毁时失效。`lookup` 的指针还要求制品容器保持不变。
  首版计划只供创建它的会话编译。会话身份随移动转移，不能以对象地址或输入
  指纹代替身份。即使快照相同，其他会话也拒绝直接编译该计划。工作线程接收自持有的请求，
  用相同输入重建计划并核对指纹，不能直接传 Slang 模块。代价是重复分析，
  在实测证明成本过高前，避免增加跨进程编译对象协议。
- 分析修订覆盖快照修订、根、条件、实际源码和依赖。解析时校验目录与会话输入一致，
  定义修订还覆盖采用的关联及规则。计划指纹包含输入修订、Program、投影结果、
  实际编码、目标配置、工具链版本和策略。条件分支新增依赖按实际构建记录，
  制品指纹再纳入这些依赖。缓存复用前逐项复核，包含可能改变解析结果的缺失文件。
  同一逻辑键不保证代码、布局或管线兼容。运行时不交付源码快照和构建会话。
- 会话失败通过 `build_error` 提供步骤 `where`、位置和消息 `detail`、条件 `condition`。
  完整依赖链和独立的目标字段仍是设计目标。编译失败不写成功缓存。
  批量调度、取消尚未开始的工作和旧快照保活由调用方管理。

## 调用选择与验收

| 任务 | 当前入口 | 证据 |
|---|---|---|
| 自动配对无条件的 default Program | `build_session::compile_program` | [独立消费者](../../../examples/shader_program/main.cpp) |
| 显式配对或重导入 | `analyze` 后 `resolve`，通过 `shader_definition::programs()` 读取选择 | [配对测试](../../../tests/shader_tools/discovery.inc) |
| 按用途投影、指定目标并联合编译 | `plan` 后 `compile`，失败不返回部分制品 | [联合编译](../../../tests/shader_tools/artifacts.inc) |
| 复用已验证的完整 Program | `program_cache::compile`，检查 `reused` | [缓存测试](../../../tests/shader_tools/program_cache.inc) |
| 交付单个阶段 | `encode_stage` | [制品测试](../../../tests/shader_tools/artifacts.inc) |

[会话原型](../../records/shader-tools.md#shader-tools-会话原型)已验证单模块条件隔离、
固定签名配对和工作线程重建。[计划验收](../../records/shader-tools.md#shader-tools-构建计划)已覆盖单模块投影与目标集合。
[缓存验收](../../records/shader-tools.md#program-编译缓存)已覆盖跨模块依赖变动。
真实 Sidecar 的重导入和宿主队列深拷贝属于下游集成验收。

[Program 缓存](shader.md#program-增量编译)已支持线程内复用。
已验证独立消费者的[阶段制品交接](../../records/shader-tools.md#阶段制品交接)。真实 Cooker 集成由 Gneiss 负责。
后续变更按 [公共 API 验收](../public-api.md)
和[可选工作](../../plans/implementation.md#可选工作)推进。
