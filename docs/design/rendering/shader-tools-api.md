<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Shader Tools 公共 API 草案

**状态为候选，尚未提供这些新签名。** 评审重点是独立应用能否直接构建一个 Program，
以及 Gneiss 能否在导入时保存选择、在烘焙时按冻结的请求构建。今天可用的接口见
[宿主编译与定义](shader.md#宿主编译与定义)和[安装指南](../../guides/build.md#宿主着色器工具)。

依据为 v0.280 的 Shader Foundation §1–5、§8，Render 的「从源码到绘制的 C++ 边界」，
Resource 的 AF04–06 和 Asset Pipeline 的 APC31、IBC06–07、41。沿用项目已选的
Slang 前端和 Caors 类型。原设计规定数据交接，下面的文件切分、类型和函数名供评审。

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

## 候选头文件布局

均位于 `include/granit/shader_tools/`，仍只链接 `granit::shader_tools`。
每个头可单独包含。表中列出主要声明，框内只展开新增和变更部分。

| 文件 | 主要声明与依赖方向 |
|---|---|
| `diagnostic.h` | `diagnostic`、错误阶段、依赖链与 Caors 结果 |
| `source.h` | 读取器、模块、声明定位、源码清单，依赖诊断 |
| `program.h` | 入口组合、选择来源、重导入证据，依赖源码声明 |
| `definition.h` | 组合定义、Feature 域与来源，依赖 Program |
| `variant.h` | 逻辑输入、规范键、投影和计划，依赖定义 |
| `reflection.h` | 字段、资源、阶段接口、目标布局与核对，依赖基础声明 |
| `artifact.h` | 目标代码、实际入口、布局、摘要与依赖，依赖反射和变体 |
| `cache.h` | 可选宿主缓存，依赖制品。无全局缓存或磁盘格式 |
| `compiler.h` | 会话、分析、解析、计划和编译请求，聚合上述调用所需声明 |

源码发现可以单独使用。逻辑定义不依赖目标反射。运行库、材质和 GPU 公共头不反向包含
上述文件。构建时用现有 [宿主目标](../../../src/shader_tools/CMakeLists.txt) 的
`FILE_SET` 安装，Slang、验证器和 SPIR-V 解析实现留在宿主。

## 最小声明轮廓

以下 C++20 片段按顺序连读。为精简篇幅，复用[现有声明](../../../include/granit/shader_tools/compiler.h)
中的 `stage`、`shader_macro`、`feature_input`、`variant_key`、`portable_interface` 等。
私有存储和实现省略。不同于当前 `compile_input::target`，阶段用 `stage` 表达，
目标格式用 `target` 表达。全部新签名只用于验证调用关系。

### 源码与 Program

```cpp
namespace granit::shader_tools {
enum class target { spirv, wgsl };
enum class step { read, analyze, resolve, plan, compile, validate };
struct build_error {
  step where;
  diagnostic detail;
  std::vector<std::string> dependency_chain;
  std::string program, entry;
  std::optional<target> backend;
};
template<class T> using build_result = caors::result<T, build_error>;
using source_reader = std::function<build_result<std::optional<std::string>>(std::string_view)>;

struct source_snapshot {
  caors::sha256_digest revision;
  source_reader read;
};
struct analysis_case {
  std::string_view key;
  std::span<const shader_macro> macros;
};
struct entry_ref {
  std::string module, function, signature, condition;
  stage execution;
};
enum class declaration_kind { function, resource, type, specialization };
struct declaration {
  declaration_kind kind;
  std::string module, path, signature, condition, location;
};
class source_catalog {
  friend class build_session;
  source_catalog();
public:
  std::span<const std::string> modules() const &;
  std::span<const std::string> modules() const && = delete;
  std::span<const declaration> declarations() const &;
  std::span<const declaration> declarations() const && = delete;
  std::span<const entry_ref> entries() const &;
  std::span<const entry_ref> entries() const && = delete;
  std::span<const dependency> dependencies() const &;
  std::span<const dependency> dependencies() const && = delete;
  caors::sha256_digest revision() const;
};
struct program_selection {
  std::string key;
  std::vector<entry_ref> entries;
};
enum class pairing_source { automatic, settings, source };
enum class import_kind { initial, reimport };
struct import_request {
  import_kind kind;
  pairing_source authority;
  std::span<const program_selection> settings;
  std::span<const program_selection> previous;
  definition rules;
};
class shader_definition {
  friend class build_session;
  shader_definition();
public:
  std::span<const program_selection> programs() const &;
  std::span<const program_selection> programs() const && = delete;
  definition rules() const &;
  definition rules() const && = delete;
  caors::sha256_digest revision() const;
};
}
```

`analyze` 只枚举指定的有限条件集。空集表示一次无宏分析，显式条件键须非空且唯一。
按条件记录声明和实际依赖。不能跨互斥条件拼凑配对，计划须核对实际编码下的入口。
普通函数库允许零入口。未标注阶段的函数由显式路径指定模块、名称和阶段，编译器复核。
锁定 SDK 的 `IModule::getDefinedEntryPointCount` 与 `findAndCheckEntryPoint` 可分别
支持枚举和检查。跨模块条件覆盖及重载定位仍需实测。

### 配对来源与重导入

`kind` 由宿主根据资产历史决定，不能根据缓存是否命中推断。首次导入要求
`previous` 为空，已有 Program 的重导入要求提供上次成功保存的完整表。
只有 `settings` 来源允许传非空设置表。设置与源码同时声明配对时拒绝解析。

| 配对来源 | 首次导入 | 重导入 |
|---|---|---|
| `automatic` | 唯一顶点加唯一片元或单个计算入口，生成局部键 `default` | 按原配对逐项复核，新增入口不参与竞争 |
| `settings` | 校验显式设置表 | 校验当前设置并与历史表比较 |
| `source` | 解析并校验源码组合声明 | 重新解析源码并与历史表比较 |

历史表是连续性证据。按区分大小写的 Program 键、阶段、模块、函数、签名和条件键
比较，忽略行号、函数体和目标槽位。旧入口消失、歧义、同键换绑或历史缺失时失败。
新增、删除组合或切换来源须由宿主显式确认迁移，再按新基线解析，成功前保留原证据。
宿主将来源和 `programs()` 深拷贝到候选记录，并单独保存输入修订用于过期检查。

- 同一 Shader 中一个顶点、两个可用片元须显式配对。多个 Program 可共享顶点入口。
  纯深度路径须显式指定，计算入口独占一个组合。Program 无独立文件、资产 GUID、
  GPU 所有者或释放操作。
- `rules` 借用现有 Definition IR 中的 Feature、消费集合及可选的 Pass 关联。
  以区分大小写的局部键连接 `program_definition` 与入口表。缺少、重复、孤立或冲突的
  关联均失败。首次自动组合且无 Feature 时可由工具合成已知空消费集合。
  只有简单无条件样例允许这样推导，未知消费不能默认为空。
  模板的默认资产、公开参数 ID 和渲染状态归模板，不能从目标槽位反推。

### 计划、结果与会话

```cpp
namespace granit::shader_tools {
struct target_profile {
  target format;
  std::string profile;
};
struct program_request {
  std::string_view program;
  std::span<const feature_input> inputs;
  std::span<const target_profile> targets;
};
class program_plan {
  friend class build_session;
  program_plan();
public:
  const variant_key& key() const &;
  const variant_key& key() const && = delete;
  std::span<const target_profile> targets() const &;
  std::span<const target_profile> targets() const && = delete;
  caors::sha256_digest fingerprint() const;
};
struct entry_artifact {
  entry_ref source;
  std::string emitted_name;
  std::variant<std::vector<std::uint32_t>, std::string> code;
  portable_interface layout;
};
struct target_artifact {
  target_profile profile;
  std::vector<entry_artifact> entries;
  caors::sha256_digest digest;
};
struct program_artifact {
  variant_key key;
  std::vector<target_artifact> targets;
  std::vector<dependency> dependencies;
  caors::sha256_digest fingerprint;
};
class build_session {
  build_session();
public:
  static build_result<build_session> open(source_snapshot snapshot);
  build_session(build_session&&) noexcept;
  build_session& operator=(build_session&&) noexcept;
  ~build_session();

  build_result<source_catalog> analyze(std::span<const std::string_view> roots,
                                       std::span<const analysis_case> cases = {});
  build_result<shader_definition> resolve(const source_catalog&, import_request);
  build_result<program_plan> plan(const shader_definition&, program_request);
  build_result<program_artifact> compile(const program_plan&);
};
}
```

`profile` 是宿主工具已知的能力配置标识。草案首个配置为 `portable`，分别约束 Vulkan
和浏览器 WebGPU。未知标识、重复目标、空目标或超预算须报告错误。不能根据宿主平台
改变 Shader。按 v0.280 §8 核对四组资源、每阶段上限及对齐等联合限制，运行时仍核对
实际设备授予的能力。能力配置扩展和 Native Extended 不在本轮定稿。

`plan` 校验完整输入，再按 Program 投影离线维度。按 GUID 排序用于逻辑键，编译供值
遵循真实形参顺序。缺值、零、false 分开处理。宏、泛型和链接常量是可选编码方式。
先复用已验证的整数宏。采用其他方式前需验证实参槽位、约束和目标支持性。
Pipeline 创建时的特化值、运行时阈值不混入离线键。

`compile` 按目标联合验证入口、插值、位置、绑定种类、可见阶段及缓冲布局。
同一槽位冲突时报告双方入口，不能按声明顺序覆盖。按实际目标记录入口名与布局，
允许有证据的目标重映射。SPIR-V 用字序列，WGSL 用文本，格式与载荷不一致即失败。
验证器由宿主适配，调用方不拼 Tint 命令。当前[物理核对](shader.md#宿主编译与定义)
只覆盖单入口子集，不能单凭回译块大小推断业务字段一致。验证依赖缺失时返回诊断。
所有请求目标通过后才返回结果。单目标请求不能声称已通过双端验收。

## 两条使用路径

以下是候选签名的调用示意。为方便评审，例子显式传播失败。宿主提供读取器和可用的
验证环境。独立应用只传一个含唯一图形组合的根模块，无需创建 Device 或资产数据库。

```cpp
namespace st = granit::shader_tools;

st::build_result<st::program_artifact> build_triangle(st::source_snapshot snapshot) {
  auto session = st::build_session::open(std::move(snapshot));
  if (session.failed()) return caors::unexpected{session.error()};
  std::string_view roots[] = {"triangle.slang"};
  auto catalog = session.value().analyze(roots);
  if (catalog.failed()) return caors::unexpected{catalog.error()};
  st::import_request first{st::import_kind::initial, st::pairing_source::automatic, {}, {}, {}};
  auto shader = session.value().resolve(catalog.value(), first);
  if (shader.failed()) return caors::unexpected{shader.error()};
  st::target_profile both[] = {{st::target::spirv, "portable"}, {st::target::wgsl, "portable"}};
  auto plan = session.value().plan(shader.value(), {"default", {}, both});
  if (plan.failed()) return caors::unexpected{plan.error()};
  return session.value().compile(plan.value());
}

// 返回值借用 artifact。按格式和阶段查找，不依赖两个数组的排列顺序。
const st::entry_artifact* lookup(const st::program_artifact& artifact,
                                 st::target format, st::stage execution) {
  for (const auto& output : artifact.targets)
    if (output.profile.format == format)
      for (const auto& entry : output.entries)
        if (entry.source.execution == execution) return &entry;
  return nullptr;
}
const st::entry_artifact* lookup(const st::program_artifact&&, st::target, st::stage) = delete;
```

Gneiss 先将 `vs_main` 与 `fs_surface`、`fs_id` 配成 `surface` 和 `picking`。
导入器从配置恢复两个组合，成功后向已有 Sidecar 候选提交提供选择证据。
Cooker 可以在另一会话按同一输入重建定义。下面的 `requests` 已由调用方收集，
每项包含一个用途的完整输入。先生成全部计划，再由 Cooker 去重、核预算并冻结。

```cpp
// 三个声明已在目录中唯一定位。首次确认后，宿主保存这两条配对。
std::vector<st::program_selection> select_programs(
    st::entry_ref vs_main, st::entry_ref fs_surface, st::entry_ref fs_id) {
  return {{"surface", {vs_main, fs_surface}}, {"picking", {vs_main, fs_id}}};
}

st::build_result<st::shader_definition> restore_shader(
    st::build_session& session, const st::source_catalog& catalog,
    std::span<const st::program_selection> settings,
    std::span<const st::program_selection> saved, st::definition rules) {
  return session.resolve(catalog, {st::import_kind::reimport, st::pairing_source::settings,
                                   settings, saved, rules});
}

st::build_result<std::vector<st::program_plan>> plan_shader(
    st::build_session& session, const st::shader_definition& shader,
    std::span<const st::program_request> requests) {
  std::vector<st::program_plan> plans;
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
  std::string location;
};
struct frozen_request {
  std::string program;
  std::vector<frozen_input> inputs;
  std::vector<st::target_profile> targets;
  caors::sha256_digest expected;
};

// 工作线程已在同一输入快照上打开自己的会话并恢复定义。
st::build_result<std::vector<st::program_artifact>> cook_shader(
    st::build_session& session, const st::shader_definition& shader,
    std::span<const frozen_request> frozen) {
  std::vector<st::program_plan> plans;
  for (const auto& item : frozen) {
    std::vector<st::feature_input> inputs;
    for (const auto& f : item.inputs)
      inputs.push_back({f.guid, f.source, f.value, f.location});
    auto next = session.plan(shader, {item.program, inputs, item.targets});
    if (next.failed()) return caors::unexpected{next.error()};
    if (next.value().fingerprint() != item.expected)
      return caors::unexpected{st::build_error{
          st::step::plan, {"", "冻结计划已过期"}, {}, item.program, {}, {}}};
    plans.push_back(std::move(next.value()));
  }
  std::vector<st::program_artifact> candidate;
  for (const auto& plan : plans) {
    auto built = session.compile(plan);
    if (built.failed()) return caors::unexpected{built.error()};
    candidate.push_back(std::move(built.value()));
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
- 失败携带阶段、源位置、依赖链以及已知的 Program、入口和目标。声明消失、
  读取失败、目标不支持、绑定冲突和验证器缺失要能定位到不同步骤。编译失败
  不写成功缓存。批量调度、取消尚未开始的工作和旧快照的保活由调用方管理。

## 与现有接口对照及验收

| 当前实现 | 草案中的调整 | 首个独立消费验证 |
|---|---|---|
| `compile_slang` 一次接收单入口和整数宏 | 会话内部复用编译能力，分开分析与代码生成 | 纯库、未标注函数、条件入口、跨模块共享顶点 |
| `program_definition` 只有键和离线消费信息 | 定义拥有经解析的阶段配对，关联现有规则 | 清缓存重导入不改键，新增入口不抢占，缺失旧入口拒绝 |
| `validate_definition`、`project_variant` | 保留纯逻辑校验与投影，计划复用同一规则 | Detail 仅影响颜色，AlphaTest 同时影响深度与阴影 |
| `compiled_shader` 固定返回两份代码 | 按请求目标和阶段取制品、实际入口及布局 | 单端成功、双端成功、第二目标失败无部分结果 |
| `reflect_portable_pair` 由调用方传回译结果 | 保留底层检查，普通编译内部完成验证 | 同槽异型拒绝，两个真实后端验证像素和绑定 |
| `slang_cache` 缓存单入口 | 先做会话内复用，跨会话缓存按实际输入重验 | 变更 import、条件、工具版本和缺失文件后重新生成 |

[会话原型](../../records/acceptance.md#shader-tools-会话原型)已验证单模块条件隔离、
固定签名配对和工作线程重建。正式实现还须验证跨模块依赖变动、完整指纹与目标配置、
真实重导入证据以及队列中嵌套视图的深拷贝。

实施顺序为声明发现与恢复、Program 联合验证、目标制品与缓存、双端安装消费者。
每步先验证独立工具与 Cooker 两种调用，然后迁移现有调用方并删除已取代入口。
已提供的 API 在本轮文档评审中保持原样。后续变更按 [公共 API 验收](../public-api.md)
和[实施计划](../../plans/implementation.md#slang-专题-v059)推进。
