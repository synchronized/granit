<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Granit Public API：Codex 实施规范（提案 v1.2）

- 仓库：`synchronized/granit`
- 基线：`main @ 7d6d30469f74af1e8463b655c45b335a709c0053`（2026-12-20 复核，已合入 Slang 验证特性）
- 状态：按单版本交付规划，[API-00 评审稿](../design/public-api.md#api-00-使用侧评审稿)与[基线结果](../records/acceptance.md#api-00-使用侧基线)已整理，目标签名待确认，尚未实施。
- 用途：作为 Codex 在 Granit 仓库内分阶段实现、测试、迁移及提交评审的任务输入。本文中的新增名称和签名是候选，现有源码与经批准的设计契约优先。
- 背景：Granit 是 Caors、Granit、Gneiss 三个项目的一环，也必须能够作为独立 C++ 图形和渲染库使用。

[已有公共 API 使用侧评审](public-api-review.md) · [公共 API 评审方法](../design/public-api.md) · [正式实施任务](implementation.md)

> 本文是面向独立使用体验的后续候选实施方案，不替代上述评审与现有契约。关于保留现有入口的建议仅适用于本候选方案的渐进评审；项目 0.x 默认不承诺 API/ABI 稳定，是否保留被取代的接口由维护者按仓库规范确认。

## 单版本开发顺序

本专题纳入 [v0.77.0](v0.77.0.md)。下表各阶段可独立评审，统一随该版本交付。
[现有任务](implementation.md)继续维护正式编号和依赖。本表只分配本专题增量。

| 内部阶段 | 使用侧目标 | 开发顺序 | 进入下一阶段的证据 |
|---|---|---|---|
| A 使用侧设计 | 三类调用方都能看懂目标用法 | API-00 同步评审 06 的目标用法 | 四条现状调用链、三个目标程序、接口取舍与迁移清单完成评审 |
| B 基础接口 | 从安装包上传和读回数据，离线构建单个 Program，创建与编辑材质 | API-00 评审后分别推进 01、02、03a | 无窗口读回一致，简化编译与完整路径产物等价，材质迁移后旧快照仍可绘制 |
| C 场景与图 | 自定义渲染器可独立绘制，标准场景可共享给两个视图 | API-05a 可提前验证，01、03a 后接 04，完成标准 PBR 参数用例 | 自定义图不链接 Standard，标准场景双视图独立暂停和恢复，图预算拒绝可解释 |
| D 标准渲染 | 普通应用用标准前向渲染完成一帧，高级用户可追加 Pass | 复核早期设计，依次完成 06a、06b，最后迁移 model_viewer | 同场景新旧路径双端像素对照通过，追加 Pass 可用，窗口重建及关闭排空通过 |

### 开发批次

1. **先做 API-00，提前评审 API-06。** 在现有四条调用链上写出下表三个目标程序。
   先画出一帧中等待、提交、失败和释放的位置，再决定哪些步骤交给 Standard。
   输出按模块分组的签名草案和新增、替换、保留、暂缓清单。只评审协调器的输入、
   输出和责任，不在此时新增类型。草案与可编译的现状示例分开标明。
2. **基础接口分开验证。** 01 先交无窗口示例，再判定初值请求是否值得增加。
   02 从单一默认 Program 开始。03a 先定描述符和参数查询，再用标准材质验证。
   三项可独立评审。若示例证明现有入口足够，记录理由和用法即可关闭对应扩展。
3. **先跑通没有协调器的场景。** 以 05a 验证自定义图，以 04 验证网格、场景和视图。
   用现有 [standard_surface](../../include/granit/standard/material/surface.h)
   表达基础色、金属度和粗糙度，核对批量更新与参数打包。若调用方仍要重复打包，
   再评审语义化输入。保留一条手工 recipe 路径作为协调器的对照。
4. **最后交付协调器。** 06a 先证明输出可接自定义 Pass，06b 先离屏回读再窗口呈现。
   对照 [model_viewer](../../examples/model_viewer/viewer.h) 记录迁移前后由应用维护的
   请求、缓存、等待点和失败出口。保留高级控制用例，双端像素断言放在 tests。
   如果现有 recipe/runtime 足够，优先扩展示例，避免创建同功能协调器。

| API-00 目标程序 | 调用方保留的控制权 | 要回答的设计问题 |
|---|---|---|
| 无窗口 GPU | 宿主推进、提交结果处理、读回和排空 | 初值由谁复制，上传何时提交，资源何时安全可用 |
| 自定义 Render Graph | 声明输入输出、选择预算、绑定外部资源和提交 | 如何从图诊断定位被裁剪的 Pass、缺失导入及预算不足 |
| 标准 PBR 场景 | 选择场景快照、视图和目标，追加 Pass，取得图像及呈现 | 哪些状态能跨帧复用，第二个视图如何隔离历史，准备失败如何继续绘制 |

### 范围和验收规则

- 每个批次先编译现有消费者，再评审目标调用方式。为每个异步入口标明谁推进、
  是否提交、何时转移所有权及丢弃请求后的责任。评估模块聚合头的依赖和编译成本，
  保留细粒度包含方式。宿主工具与目标运行库分开消费。
- API-07 的文档和安装消费随各项交付。按第 6 节复验受影响的共享、静态及 Web 路径，
  宿主编译与设备运行分别留证。现有发布门禁仍按[发布指南](../guides/release.md)执行。
  阶段检查可提前发现问题。所有必交阶段完成后，在同一候选提交统一验收。
- 03b 仅在实际调用仍反复手写发布流程时评估，05b 需有现有图无法表达的 Pass，
  异步适配需有明确的宿主调度需求。三者均不占用本版的必交范围。
  不新增顶级模块，不实现 Gneiss 的 World、资产导入、Cooker 或调度器。

## 1. 总目标与执行方式

**目标不是重写 Granit，而是降低正确使用 Granit 的难度。** 保留 GPU 显式生命周期、Render Graph 资源声明、Shader Program 逻辑身份及 Material 快照模型，在其上增加有限、可组合、容易学习和能够独立使用的 API。

调用方应能选择：

1. 只需要 GPU：创建设备、创建资源、上传、记录命令、提交、读回。
2. 自定义渲染器：直接使用 GPU、Render Graph、Rendering 的公开接口，不依赖内置 Standard renderer。
3. 常规 3D 渲染：使用标准材质、网格、场景、视图和可选的前向渲染协调器，减少生命周期和 recipe 装配样板。
4. Gneiss 集成：复用相同 Granit 底层 API、材质和图定义，把复杂调度、资产管理、World、Cooker 留在 Gneiss。

### 1.1 Codex 的工作纪律（强制）

- 首次进入仓库先阅读 `AGENTS.md`（如存在）、其中指向的说明、现有架构与公开契约、`docs/plans/implementation.md`、`docs/plans/v0.77.0.md`、验收记录、CMake 与测试配置。若当前 HEAD 不同，输出实际 SHA、差异、对本提案的影响；禁止回退 HEAD 或覆盖已有修改。
- 先做 API-00，只审计并提出实施清单。维护者确认后，一次只做一个已授权的任务或明确授权的连续任务。每项任务先写小型调用方示例、行为契约和测试，再实现。
- 仓库内已有的任务编号和发布计划是正式计划。本文件 API-xx 是提案工作编号；不要未经确认编造正式版本号、新任务编号或更改 v0.77.0 的发布门禁。各阶段按版本计划交付，新增签名须先评审。
- 优先复用现有实现、命名风格（snake_case）、Caors 类型、错误枚举和构建配置。不要为了接口看起来美观而大规模改名、复制管线、添加代理层或引入新依赖。
- API 草案中的 C++ 签名及示意代码不能直接视为已存在或已编译。核对准确的命名空间、模板参数、所有权和返回值后，才写真实代码；以真实独立消费者编译为准。
- 不修改 Caors/Gneiss 仓库、依赖 pin、发布标签、CI 发布流程，不推送、不创建 PR、不发布制品；这些都需维护者另行授权。
- 遇到架构契约冲突、错误模型不足、ABI/序列化变化、潜在破坏现有消费者、无法证明资源安全或需要引入新的顶级模块时，停止相关任务、提交证据和备选方案，等待确认。保持其他工作不被破坏。

### 1.2 实施成功的可观察结果

- 新消费者能用公开文档完成无窗口 GPU 最小程序、基础网格材质准备、简单 offscreen 渲染和可选窗口绘制。
- 复杂消费者仍可使用现有 request、encoder、graph builder、material prepare/publish、recipe/instantiation 等精细控制链路。
- 便捷层不隐藏资源所有权、进度推进、预算不足、不确定提交、设备丢失或 GPU 退休；没有隐式阻塞或全局状态。
- 独立 CMake 消费者无需 Gneiss、无需整套源码树；宿主 Shader 工具不成为运行时依赖。
- 高层与低层实现共享一条业务和安全校验路径，现有失败语义保持不变。
- 用真实调用示例比较 API 改造前后的重复代码、显式阶段数、可诊断性、编译和运行效果；不以虚构 LOC 目标或测试数量替代行为验收。

## 2. 边界与分层契约

```text
                独立 C++ 应用                  Gneiss
               /          \               (World / Asset / Cooker / Host)
     直接精细控制      可选标准渲染入口 ←────── 可按需集成
            |                  |
            |          Granit Standard
            |                  |
            +-------- Granit Rendering (材质 / 场景 / 视图 / 绘制)
            |                  |
            +-------- Granit Render Graph (逻辑资源与图执行)
            |                  |
            +-------- Granit GPU (设备、资源、提交、生命周期)
                               |
                             Caors

       Granit Shader Tools (宿主) → 已验证的 shader/program 制品 → 运行时
```

此图为职责示意，实际 CMake 依赖关系以现有仓库为准，不能据图强制调整层间依赖。

| 层 | 应负责 | 不应负责 |
|---|---|---|
| Caors | 通用基础类型、结果、数学、字节存储及现有基础设施 | Granit 的材质、Render Graph 语义 |
| GPU | 后端抽象、设备、资源、命令、提交、进度和资源生命周期 | 窗口主循环、场景、资产管理、隐式全局设备 |
| Render Graph | 声明式资源版本、访问范围、依赖、裁剪、记录和执行 | ECS、场景拥有权、任意未声明的 GPU 访问 |
| Rendering | 材质定义/实例/快照、网格、渲染场景、视图、绘制数据 | Gameplay World、资产 GUID 注册数据库、文件监控 |
| Standard | 可复用的标准材质、渲染技术、默认组合和可选协调器 | 强制渲染路径、Host、Window、Scheduler 或项目级资产管理 |
| Shader Tools | Slang 宿主构建、分析、导入选择、变体映射、编译/验证及缓存 | 运行时 Slang 编译依赖、替代 Gneiss Cooker |
| Gneiss | 世界与资产、持久化逻辑身份、导入器、Cooker、宿主调度和编辑器 | 复制 Granit 的 GPU 或渲染资源安全机制 |

沿用三项目协作设计中独立消费、Caors 复用、CPU/GPU 分离、非阻塞、可选 Frame、简单入口与精细入口共存、逻辑与物理资源分离等约束。Granit 不反向依赖 Gneiss；不强制用户采用 Async/Jobs、ECS、GLFW/SDL、ImGui 或新的事件循环。

## 3. 从现状到目标 API

### 3.1 保留、扩展与禁止的变更

| 模块 | 已有核心入口（基线） | 建议新增或改善（候选） | 不应替换/隐藏 |
|---|---|---|---|
| GPU | `create_instance`、`instance::request_device`、资源请求、upload batch、queue submit | 简单初始数据上传请求（先 buffer）、独立使用范例、统一进度说明 | request 语义、submit receipt、close/drain、资源 ref/owner 区分 |
| Shader Tools | `build_session::analyze/resolve/plan/compile`、`program_cache` | 自动选择场景的 `compile_program` 便捷函数 | 快照、重导入、变体、验证、缓存失效、制品 v2 |
| Rendering / Material | `material_template::create`、`material_instance::edit/prepare/publish/current` | 描述符创建、参数名称查询、可选安全 commit request | 稳定 ID、批量原子编辑、旧快照、跨 Program、迁移 |
| Rendering / Mesh & Scene | 现有 geometry、scene、view、draw list | 真正减少独立用户样板的 mesh 上传入口和最小场景示例 | 原有资源模型、场景对象 ID、视图和快照 |
| Render Graph | `builder`、`graph::compile`、`compiled_plan`、`execution` | 文档和必要的增量可组合录制接口 | 图版本、声明访问、裁剪、诊断、分配/退休、提交状态 |
| Standard | 标准材质、forward recipe、pipeline runtime、阴影/天空/光照 | 可选 `forward_renderer` 协调器，使用现有 recipe 和 graph | 独立技术组合、导入绑定、图执行、用户自定义渲染 |

任何新增便捷操作必须具备独立价值：能用现有方法清晰完成且只需一两行时，优先补文档，不新增同义 API。

### 3.2 全局 API 规则

- 有复杂且长期演化的参数才引入 `*_desc`；描述符不承担隐式 GPU 操作。默认值合法、自解释且保持既有行为；后端相关必需项不得被猜测。
- `create/open` 用于同步构建（可能同步进行 CPU/宿主工作），不得暗中等待 GPU；当 GPU 工作可能延迟时使用项目现有 `request`、`begin` 或 `prepare` 模式。命名允许沿用现有接口，不强制一次性统一全部 request 类。
- 使用既有 `caors::result` 和各模块具名错误类型；不能用 bool 或空指针吞掉后端错误。明确“正在等待”“成功”“终止失败”及“已取值/失效”的区别。
- `try_take()` 表示单次转移结果；`poll(...)` 的具体返回值按所属类型的契约（不可把不同类型的 false 推广为同一失败语义）。应在公共头和示例中指明谁负责 `instance.poll()`。
- 编译期计划、CPU 快照、设备资源、借用 ref、在途提交及本轮输入的寿命分开阐述。异步操作必须自持所需字节、声明、回调和资源引用，或给调用方可验证的明确保活契约；不可借用临时 span/string_view 后继续异步访问。
- 保留有独立用途的精细控制入口。0.x 完全被替代的签名随调用方一并迁移，默认不留兼容转发。未承诺 ABI 时也不得无意识破坏；新增公开类型需核对导出宏、符号、头文件自包含、移动/析构语义、静态/动态库消费和文档。是否弃用旧 API 由维护者决定。
- 测试异步行为不得依赖固定 sleep 或偶发性调度。测试环境可使用超时作为测试防挂起的上限，库本身不得隐式阻塞或旋转等待。

## 4. 逐项实施规范

### API-00：审计、确定基线、建立调用方样例（P0，首次只做本项）

**输入：** 当前工作树、正式设计/计划、公开头文件、独立安装用例和 model_viewer。

读取至少：

- `include/granit/gpu/device.h`、相关资源和 shader library 公开头。
- `include/granit/shader_tools/source.h`、`program.h`、`variant.h`、`compiler.h`、缓存定义及测试。
- `include/granit/rendering/material.h`、scene/view/geometry 等真实公开头。
- `include/granit/render_graph/graph.h` 及 standard forward recipe、pipeline runtime 实际定义。
- `examples/model_viewer/viewer.h` 及其余 viewer 文件、`tests/packaging/gpu/graph_case.h`、`docs/plans/v0.77.0.md`、`docs/records/acceptance.md`、发布指南、CMake presets 和 CI。

**交付：**

1. 实际 HEAD 和未提交工作状态；现有公共 target、依赖及可用测试命令；明确哪些环境当前不可用。
2. 从现有代码提取四条真实调用链：buffer 上传到可用、Slang Program 创建、material 更新到可发布、单视图渲染到提交/呈现。
3. 每条调用链标出重复样板、所有者、等待点、失败出口、可以安全合并的步骤和不可合并的步骤；输出当前 vs 建议的最小示例。
4. 输出候选 API 名称、准确签名草案、所属头文件、已有能力是否足够、测试矩阵和推荐实施范围；对尚未核实的内容标记 TBD。
5. 基线测试结果（或逐项说明无法执行及原因），记录待解决的现有故障。本项只确认实施范围与设计，不改运行时。

**出口：** 维护者确认后进入 API-01；本项不改公共接口或运行时行为。

### API-01：GPU 入门与资源初值请求（P1）

**现状依据：** `create_instance(desc={})`、`instance.request_device(device_desc={})`，设备请求通过 `try_take()`；由宿主推进 `instance.poll()`。设备是可移动所有者；默认队列是借用入口。当前上传需资源请求、upload batch、finish、submit 与结果观察。

**实现顺序：**

1. 先添加不会引入窗口依赖的最小 GPU 指南/独立消费者：请求设备并推进、buffer 创建和上传、读回、请求关闭与排空。宿主示例区分 desktop 循环与 browser 让出事件循环。
2. 证明有必要后，为单 buffer 引入候选 `request_buffer_with_data`（或审计后与现有 `request_buffer` 一致的重载）；先核对现有第二参数 `debug_name`，用默认调用、名称、`{}` 和带初值调用验证重载无歧义。若歧义无法消除，采用独立名称。第一轮不把纹理、上传队列、mesh builder 全部改造。
3. 同步复制数据或接收 Caors 自持有 buffer；在返回前完成参数合法性验证及自持有状态构建。对容量、长度、偏移、算术溢出、usage、对齐、跨设备、关闭/丢失等使用现有规则。
4. 实现仅编排既有资源分配与上传路径；结果交付前满足文档声明的可使用条件（建议明确：初始化上传已达到 GPU 完成要求，资源可用于后续规定用途）。单纯 submit accepted 不等于完成；如果项目既有可用性契约允许更早交付，必须精确写明依赖和安全证明并评审。
5. 保留原 upload batch 用于批量操作与调用方控制。纹理初值只在有验证颜色空间、行布局/层/子资源和格式的独立需求时另立任务。

**建议调用形状（示意，非现有接口）：**

```cpp
// gpu::device d 已经由调用方通过 instance 的 request 获得。
// candidate：一次性输入必须在返回前复制或转为持有字节。
// auto pending = d.request_buffer_with_data(desc, bytes);
// 由宿主继续 instance.poll()。
// 按请求实际接口取值；只有符合可使用契约时交付 buffer。
```

**必须保留的 submit 语义：**

| receipt.status | 调用方策略 |
|---|---|
| rejected_reusable | 命令仍可使用；仅针对明确可重试的 issue，在条件变化时有限重试。非法参数等不能盲重试。 |
| rejected_consumed | 原命令不能重用；报告原因，按既有契约决定是否重新构建。 |
| accepted | 工作已接纳；跟踪已有 observer/退休规则；不再提交同一内容。 |
| indeterminate | 提交接纳未知，禁止盲目重试；进入现有故障/关闭处理路径，保留事实和诊断。 |

丢弃请求仅取消观察或放弃未进行的阶段，不能宣称已接纳的 GPU 工作被取消。资源必须按现有规则退休。关闭是否已排空与是否曾发生故障是独立事实，继续使用 `request_close()` / `close_status().drained()` 及故障报告接口。不得引入自动驱动线程、全局默认设备、默认同步等待。

**验收：** 零/错误字节、溢出、正常上传/读回、短生命周期输入、容量拒绝可重用、消耗性拒绝、未知接纳、设备关闭/丢失、取消和延迟退休；对比旧 batch 像素/字节结果。无窗口消费者独立构建，无 Gneiss。

### API-02：Shader Program 便捷构建（P1）

**现状依据：** `build_session::open(source_snapshot, validation_tools)` → `analyze(roots, cases)` → `resolve(catalog, import_request)` → `plan(shader, program_request)` → `compile(plan)`，宿主同步、创建线程专用。快照包含逻辑 reader 与 revision；成功空值=不存在，错误=不可继续。plan 归会话所有。已有 `program_cache`、旧 `compile_slang`/ `slang_cache` 可能还有消费者。

**候选：** 在完整构建会话之上增加一个 `build_session::compile_program`（如果实际头依赖更适合自由函数，则只选一个）和必要最小描述符；适用明确允许自动导入选择的一次性普通 Program。输入包含 roots、可选分析条件、program 请求（用途、变体及目标按现有类型）、明确的工具配置由 session 提供。返回既有 `build_result<program_artifact>`，原 `build_error.where`、detail、condition 不丢失。

```text
source snapshot + validation tools → build_session
roots + 自动选择规则 + program request
      ↓
 analyze → resolve → plan → compile/validate → program_artifact
```

- 首版限初次自动导入的单个 `default` Program，显式指定目标。需要条件规则或历史证据时走完整流程。便捷函数仅委托现有四段流程；按已有默认初次导入规则而非重新写 pairing 算法；模糊或无法确定的选择必须返回诊断，不猜测入口。
- 需要稳定 GUID、显式配对、上次导入证据、跨次重导入、逻辑 Feature/Variant 和 cooker 的调用者保留完整流程。不能把宏字符串当稳定逻辑变体身份。
- 如缓存不能自然复用，先不在便捷层提供缓存选项；未来必须使用同一验证链和 cache 规则，不另造缓存 key 或全局缓存。验证工具版本/策略摘要和真实查询过的依赖（含缺失路径）影响有效性；快照与工具变更不得静默命中。
- 所有目标须维持 SPIR-V 验证，WGSL 须满足当前 Tint 验证契约。跨目标只能全部成功后返回制品；保持 stage artifact v2 严格性；失败时不覆盖旧有效制品。
- 不把宿主 Slang、spirv-val、Tint 或文件系统读者带入 GPU/Standard runtime 包。不得无审计删除旧编译接口。

**验收：** 便捷与完整路径制品和反射等价；多 root、歧义、缺失与读错误、有无宏条件、指定目标、工具缺失、损坏制品、验证失败、外会话 plan、重复访问/缓存、旧制品保留、运行时无需 shader_tools。对缓存命中和失效的断言采用真实依赖记录。

### API-03：Material API 易用性（P1，先描述符与查询，后 commit）

**现状依据：** `material_template::create` 的参数包含 family/library/shader/entry/binding/parameters/resources/alpha/group；模板可通过 `with_program` 添加同族用途。实例已有数值/资源 `edit`、`set/get/has_override/clear_override`、`prepare/publish/current`、迁移。不能把它重构成直接修改 GPU uniform 的可变材质。

#### API-03a：描述符和查询

候选新增 `material_template_desc`（下方只表达字段分组，精确声明需审计）：

```cpp
// 草案：不要求改变现有参数默认值或物理布局。
struct material_template_desc {
    std::string_view family;
    gpu::shader_library library;
    std::string_view shader, entry;
    std::uint32_t binding;
    std::span<const parameter_desc> parameters;
    std::span<const resource_parameter_desc> resources = {};
    std::optional<alpha_parameters> alpha = {};
    std::uint32_t group = 0;
};
// 候选：static material_result<material_template> create(material_template_desc);
// 按名称查询同族参数 ID，例如 find_parameter(name)。
```

- 描述符入口复用已有校验和构造核心，返回时完成深复制（特别是字符串、span、含资源 bindings 的说明）。建议在同一变更中迁移长参数调用并移除旧签名，评审前列出受影响的消费者。
- 名称查询必须和现有族内唯一性规则一致，数值/资源类型应可分辨，错误/缺失明确。不以字符串、物理 binding 或数组序号替代稳定 `parameter_id`。仅在验证频繁查找有必要时缓存索引。
- 可考虑对 `draw_pipeline_request::begin` 的多参数使用描述符，内容仍表达现有 vertex、entry、目标 format、depth、groups、vertices 和 graphics specialization。本项独立小补丁，不能顺手改所有 pipeline API。
- 优先为 `standard_surface` 等真实已有标准材质添加语义化编辑示例（颜色、金属度、粗糙度等对应既有 packed 参数）。若需申请 `pbr_surface_desc`，只作为语义便捷输入，不新增第二种材质模型、不改变 Shader 布局，贴图和颜色空间遵守正式后续计划。

#### API-03b：一次提交的便捷请求（可选，需 API-03a 验收后确认）

核心目标：调用方不必为每个普通更新重复保存 prepare/poll/publish 状态，但 CPU 编辑、GPU 准备、可见快照发布仍有清晰边界。

推荐设计：`material_instance::request_commit(device)` 返回独立 move-only 候选请求；请求拥有现有 `prepared_material` 和当前操作所需的状态，不偷偷捕获裸 `material_instance*` 或 `device*`；由**显式传入当前实例与设备的完成操作**进行最终发布（例：`commit_request::poll(device, instance)`，通过 ready/pending/failed 的已有类型表达结果）。名称、具体类型和终止值以审计为准。若不能安全共享现有实例候选身份，应保留 prepare/publish 并只提供调用示例，不能以隐式所有权换取便捷。

现有高级链路继续有效：

```text
edit (CPU/资源选择) → prepare(device) → candidate.poll(device)
                                         ↓ ready
                material_instance.publish(device, candidate)
                                         ↓
                     current(device) → 不可变 material
```

行为必须保持：

- 批量编辑原子化；重复 ID、错误参数类型、非法数值或资源失败，不部分修改、不增加修订、不撤回原候选。
- 无变化不增加 revision；首次显式写入默认值确立 override。新一轮合法实际编辑撤回未发布候选；过期候选不可发布。
- 资源选择沿用当前设备域和留存规则；直接传入 prepare 的临时资源按当前契约由调用方保活至发布。若便利请求承诺自持有，须实际 retain 并测试；不能只更改文档。
- 未准备好或准备失败保留最后成功快照；`current(device)` 可能早于 CPU revision。多个用途一次发布；迁移按稳定 ID、旧快照和旧布局保持有效。
- 终止失败或重复取值不二次发布；错实例、跨设备、落后修订、候选销毁、实例移动/销毁等明确失败或安全丢弃。销毁不能假装取消已接纳上传。若显式完成操作包含发布，方法和注释必须明示，而不是一般无副作用 poll。
- 不加入逐参数隐式 GPU 上传、按每个 set 自动提交、后台线程自动发布或强制刷新所有 Scene 对象。

**验收：** 描述符与迁移前基线行为等价、临时输入生命周期、同名/重复/未知 ID、批量原子性、无变化、默认值覆盖、资源留存/释放、两轮交叉请求、发布失败保旧、多 Program、迁移、跨设备、丢失/关闭。在标准用例及自定义材质用例运行。

### API-04：Mesh、Scene、View 最小消费路径（P1）

先确认现有类型与示例中的 geometry 上传、`scene::replace/publish`、`view::consume`、draw list、bounds 等接口，不创造新的平行 `render_scene`、`render_world` 或 `mesh` 类型。

- 若 API-01 已有受测上传请求，且网格上传确有重复样板，可增加 Rendering 层候选 `request_mesh(device, mesh_upload_desc)` 或与现有 geometry 类型匹配的名称。描述顶点布局/字节、索引类型/字节、计数等现有模型中必需字段（bounds/submesh 等是否需要由审计决定），验证长度、溢出、索引合法性、布局、用法、平台格式。顶点/索引全部成功并满足可用条件才交付；一半成功时按现有资源生命周期清理。保留底层资源构造。
- 准备一个不依赖 glTF、文件系统导入器和窗口的自包含三角形/立方体数据示例，创建使用标准材质的一个或多个渲染对象；使用现有稳定对象身份、scene 发布快照和 view 消费路径。
- 只在现有批量更新接口不足且已经证明有调用需求时补薄便捷入口；不引入 ECS、全局对象分配器、资产 ID 注册表或新的 World。
- 两视图共享同一已发布 scene 快照，各自相机、尺寸、暂停/恢复和关闭；材质版本更新与 scene 发布边界清晰。渲染协调器不得把视图自己的历史写回共享 scene。

**验收：** 简单 mesh、非法索引/布局、部分分配失败、取消/生命周期、材质快照变化、旧 scene 快照保持、两个视图独立刷新；API-01 底层路径不受影响。实际 CPU 数据和 GPU 绘制效果均验证。

### API-05：Render Graph 可理解性和受控扩展（P1/P2）

**现状依据：** `builder` 构建图（资源版本、import slots、read/write、output、side_effect、after、record、finish），`graph::compile()` 得到 `compiled_plan`，`execution.begin/poll/submit` 处理实际设备和导入绑定。已有 `pass_decisions()`、`allocations()`、`validate_recording()` 等诊断。当前专用 recorder 涵盖多种 draw 路径。

**先做 API-05a（P1）；与正式 115/118 工作协调：**

- 写/复用最小图消费者：输入、目标、读写版本、无读者临时输出、显式副作用、ordering-only `after`。说明什么被裁剪、为什么被保留、何时才真正分配/复用，读取哪些已有诊断。
- 必须区分 `graph::compile()` 与实际资源准备，逻辑资源版本不是 GPU 实体；调用方不得通过声明顺序猜测实际分配或裁剪。
- 在有需要且不与当前正式计划冲突时改善诊断可读性，不能新增第二套 graph 或直接重写调度/资源分配器。

**后做 API-05b（P2，按真实集成需求单独批准）：**

- 评估添加受校验的通用 render/compute pass recording API。现有专用 recorder 保留，不为了外观统一而移除。
- 先给出最小经授权使用场景，并说明如何证明每个附件、绑定、间接资源和子资源访问都已由相同逻辑版本和范围声明。若现有 API 足够，结束于范例。
- 记录回调必须明确拥有输入和寿命、访问 proofs、设备归属；图执行不允许任意暴露 raw encoder 使访问绕过校验。不要以“高级接口”名义关闭安全检查。
- `after` 只表示顺序、不因其存在就保留无输出 pass。保留 write_mode、coverage、range、导入校验、资源预算、资源复用、GPU 退休、readback 现有契约。
- 不把多队列、跨通道合并、MRT/Storage/Compute 扩大全部作为本项前置。只有明确场景、声明/后端能力/测试均满足才按独立任务推进。

**验收：** 正常图/环/非法版本/错误范围/遗漏绑定/错误导入/保留与裁剪/显式副作用/排序，重复执行、异步在途、预算不足、accepted/indeterminate、正常回收；诊断开关不改变可观察结果。若增录制 API，至少测试未声明直接及间接访问被拒绝。不得削弱原有图测试。

### API-06：Standard Forward Renderer（P1 设计，P2 实施）

这是独立消费体验的重要组成，也是风险最高的新增层；前置为 API-03a、API-04、API-05a 的验收或明确复用已有能力。API-03b、API-05b 不必然是前置。

**现状：** model_viewer 需要自己组合 view/draw_list、光照、shadow plan/cache、opaque/environment/sky 请求、`forward_recipe::compose`、recipe definition instantiate、runtime build 和 graph execution。这条链路有价值，保留。先记录真实样板与整体状态流；如果 existing recipe/runtime 已提供可复用协调器，扩展它而非同功能新类。

**候选公共表面（不是已实现的 C++ 签名）：**

| 名称 | 职责及边界 |
|---|---|
| `forward_renderer_desc` | 标准渲染策略配置与已有 feature/option，默认值来自当前 Standard；不包含 Window、ECS 或资产系统。 |
| `forward_renderer::create(desc)` | 建议同步 CPU 侧建立配置（沿用既有错误类型）；如果实需初始化 GPU 对象，单独走明确的非阻塞准备阶段。 |
| `render_input` | 某一帧的 scene/view 快照或现有 draw 输入、显式 stable view identity、相机/光照、目标尺寸/attachment 格式及必要选项；不强制所有权类型重写。 |
| `forward_renderer::begin(input)` | 建立 move-only 的一轮准备操作，采用现有技术所需的设备、shader/资源上下文。input 中持有与借用的数据需在接口确定后写清。 |
| 准备操作的 `poll(device)` / `try_take(...)` | 非阻塞准备各渲染技术、管线等，等待由宿主负责；成功交付已准备的 recipe/可用于图组合的结果。具体选择与旧请求语义一致的一种，避免两个等价入口。 |
| 可组合 recipe | 连接现有 `forward_recipe`、graph definition、pipeline runtime；可按图资源版本与其他 pass 结合。成功准备 recipe 不保证图实际导入/分配已就绪，也不代表已提交。 |
| 可选独立绘制助手 | 如果完整独立示例证明有重复样板，再提供薄的 graph execution 生命周期辅助；直接调用现有 begin/poll/submit，不重复图实现。 |

#### API-06a：协调器与可组合输出

- 仅协调已有光照、shadow、sky、opaque/layer 等标准技术，尊重已有规则。默认采用正式 Standard 的既有行为。对新增技术、透明度覆盖、贴图/颜色空间等不得补造能力。
- 保持高级用户能够以现有 renderer technique/recipe 接入局部流程。不强迫从单个 renderer 获取所有 GPU 对象。
- 保持按设备、目标描述、stable view ID、相关 options 和有效版本管理必要 cache/history。选择合适已有 per-view 存储；若必须新增，以明确所有者和访问线程为准，提供单个 view 的失效/释放途径。不无条件每帧重建全部缓存或执行实例；先验证现有复用契约，准确区分测量与推测。
- 输入变更、resize、format change、停帧/恢复、设备重建应有明确定义。旧的有效快照/资源由原有 GPU 退休规则保护，不能因准备失败或刷新而提前释放。两个视图不能互相清空历史。
- 暂不引入 renderer 所有的 scene/world/window、自动 present、资产更新、job system、隐式 GPU 提交。

#### API-06b：独立消费图执行路径

优先交付 offscreen 独立样例，然后才做显示目标。推荐流程：

```text
宿主创建/推进 instance 与 device
    ↓
调用方发布 material/scene 快照、选择 view 及目标描述
    ↓
forward_renderer.begin → 非阻塞准备 → 可组合 recipe
    ↓
利用现有 recipe/runtime/build 组装图 → graph.compile
    ↓
execution.begin(device, bindings, budget) → poll(device)
    ↓ 准备就绪 / 满足 acquire 的现有契约
offscreen: 已具备合法输出导入绑定
显示:    按既有契约晚 acquire image；必要时处理 outdated/not_ready
    ↓
execution.submit(device[, acquired_image]) → submit_receipt/图提交结果
    ↓
accepted: 观察/退休；窗口调用方独立 present
rejected: 按 reusable/consumed 及 issue 处理
indeterminate: 不盲重试、保留故障并进入正确关闭处理
```

顺序示意应在 API-00 依据真实目标绑定和 lease 规则细化；不能把尺寸/格式未知的资源提前声明为已就绪。不得在 `poll` 中偷偷 submit 或 present；如果某阶段内部需要上传/管线准备，必须明确其现有 GPU 工作与最终场景提交的区别。

输入的结构：

- 独立调用方可只提供已建立的资源、已发布场景、相机、光源、明确 offscreen 目标描述/实际 import binding，获得可观察的绘制结果或读回。
- Gneiss 可以从自己的 World 和 Asset/Render Scene 桥接构造同样输入，并由自身 host 推进与管理多视图；无需修改 Gneiss 基础构建或依赖 Standard。
- 自定义 graph 可将 Standard recipe 的输出接到后续效果或读回，不允许未声明的资源写入。此组合应复用 existing definition/runtime 机制，不新建第二套 render graph。

**验收：** 与原 model_viewer 等价的已实现视觉路径；独立 offscreen 像素验证、真实窗口绘制、不同大小的双视图、格式/resize、暂停恢复、图预算、取得画面租约失败、容量拒绝/设备丢失、延期退休/内存在压力下稳定；验证自定义图仍可消费 Standard 输出和使用底层入口。性能只报告实测数据。

### API-07：异步适配与独立交付（P1 文档/包装，P3 可选运行时适配）

先在指南中列明各层的 request / try_take / poll / prepare / publish / execution / close 契约；复用 Caors 已有功能。不新增自用 scheduler 或要求 coroutine runtime。

如确有调用方必须把请求接入自己的协程/任务系统，另行批准可选适配器：

- 仅将现有等待状态接到用户提供的推进或恢复机制；不得自行循环 `instance.poll()`、递归推进回调、阻塞 browser、跨线程访问对象。
- 取消表示取消观察还是尚未开始的工作必须可验证；accepted 或 indeterminate 工作按既有规则处理。
- 不依赖该适配器也能使用整个 Granit；不能增加 Caors 强制依赖或改其版本。先查 Caors 实际接口，不假定它提供某个 awaitable。

交付必须遵守正式 source-oriented 发布、宿主 Caors 复用和七组 SDK 内部验收方案。不要因 API 便利层新增外部制品或把内部分发物当常规公开交付物。

## 5. 独立消费者文档与示例（每阶段同步更新）

不要把完整 `model_viewer` 当唯一教程；参考现有 tests/packaging、examples 和 guide 组织，按仓库约定新增少量可构建程序，不强迫创建下述文件名。

| 示例 | 最小功能 | 不应直接依赖 |
|---|---|---|
| 01 GPU | 无窗口、device request、buffer 初始数据或 batch、读回、关闭排空 | Gneiss、窗口库、Standard、Slang 宿主工具 |
| 02 Shader | 用可信工具编译一个小 Program，产生并验证支持目标制品；清楚失败信息 | 游戏项目资产数据库或运行时 GPU |
| 03 Materials | 标准材质或现有自定义模板，批量 edit、prepare/publish（可选 commit）、旧快照 | World、Cooker、窗口主循环 |
| 04 Offscreen | 简单 mesh、scene snapshot、view、recipe/graph、已知像素输出或读回 | SDL/ImGui、Gneiss、运行时 Shader 编译 |
| 05 Surface | 独立 host 处理事件循环、acquire/submit/present、resize/close | 编辑器、资产系统 |
| 06 Advanced graph | 使用显式图访问与自定义 pass 组合；证明无高层强制入口 | Standard（如场景确实不需要） |

CMake 指南基于 API-00 核实的真实 imported targets、find_package 方式、选项、组件和安装布局。不要从命名猜测 target。示例只链接所需公共目标（例如经核实的 `granit::gpu` 等），不得通过源码内部 include 路径或测试私有 target 侥幸成功。

每个入口文档说明：用途、最小可编译示例、输入所有权、调用线程、宿主推进、返回及错误、取消/失效、设备关闭等，使独立用户无需阅读实现便能执行正确流程。示例宿主可以采用现有 bounded pump helper；库本身不新增阻塞 wait。

## 6. 测试与验收门禁

### 6.1 每阶段检查

| 层次 | 检查内容 |
|---|---|
| CPU 测试 | 描述符、输入校验、逻辑身份、原子更新、快照、图声明/编译、缓存键等。 |
| 确定性模拟/故障注入 | 请求 wait/ready/failed、容量、提交接纳不明、部分分配、取消观察、延迟退休、关停排空和诊断。 |
| 真实后端 | 使用项目实际支持的 Vulkan / WebGPU 等平台；Windows Vulkan、Chrome WebGPU 为现有图验收指定场景。验证颜色/读回、生命周期、跨帧资源、resize、错误恢复。 |
| 安装消费者 | 不复用源码 include 私有内部路径；在清洁环境使用正式安装包/源代码父工程方式验证公共目标、依赖闭包、链接及运行。验证宿主复用 Caors，shader_tools 可被 runtime 消费者省略。 |
| 回归 | 保持现有 model_viewer、测试、正式任务（如 115/118、203、213/216）和高级调用路径，不删除或放松原有安全断言；按仓库实际 build/test/lint 流程执行。 |

禁止把模拟设备丢失报告为真实驱动故障，禁止把软件驱动测试标记为真实硬件，禁止把只编译不运行的示例标记为实际通过。环境不支持的项目标为未验证，说明缺什么、复验的命令/平台/预期；不能以全部通过结项。未来 v0.77.0 候选的同一提交七组 SDK、Caors pin、运行库身份、源包/清单校验等按照其计划独立复核，真实 Gneiss 集成不反向阻塞独立消费者。

### 6.2 强制故障测试清单

- [ ] 数据/字符串/资源输入在请求和调用返回后的寿命符合公开说明。
- [ ] 等待不会阻塞宿主，也不会因便捷层自动推进造成回调重入。
- [ ] rejected_reusable 仅安全策略重试；rejected_consumed、accepted、indeterminate 不重复提交原命令。
- [ ] 准备失败、取消观察、过期候选、提交失败、设备丢失都不伪造成功或提前回收在途资源。
- [ ] 材质 revision、跨 Program、稳定 ID、旧快照和迁移不破坏；场景快照保持不可变。
- [ ] Render Graph 裁剪、声明版本、范围、覆盖、导入、预算与实际分配诊断保持一致。
- [ ] 双视图的缓存/历史/销毁独立，无窗口绘制或计算仍可完成（复用正式验收）。
- [ ] 关闭排空与故障事实分别记录；无日志或生成诊断失败不能破坏主流程。
- [ ] 简单公共入口不依赖完整 Standard、Shader Tools 或 Gneiss（按组件应有依赖范围分别验证）。
- [ ] 高层入口与旧低层路径共享校验和实现，输出/错误语义与同场景旧路径一致。

### 6.3 成功与停止判据

一项 API-xx 可进入维护者复审的条件：

1. 明确范围及候选签名与批准方案一致，差异已解释。
2. 新/修改公开接口各有真实调用方及测试，不出现只供自身单测使用的无用途公开类型。
3. 现有兼容接口与契约保留，或经确认的迁移路径完整；导出、包、示例和文档同步。
4. 可运行测试已通过；任何未运行/失败项目如实记录，不能声称正式验收通过。
5. 风险、未确认决策、已知限制和下一步列清。涉及必要平台尚未验收的任务维持“待验证”，不声称正式发布就绪。

## 7. 迁移策略

| 旧用法 | 迁移建议 | 保留理由 |
|---|---|---|
| 手工资源 request + upload batch | 单小资源可选择带初值请求；批量/精确调度保持原路径 | 资源状态、提交控制与性能 |
| 完整 Slang analyze/resolve/plan/compile | 单一自动选择 Program 可选择便利函数 | 逻辑导入身份、重导入、多个目标、调试和 cache |
| material_template 长参数 | 改用具名描述符，迁移调用并重新编译 | 复用底层校验，保持布局与默认值，减少参数顺序错误 |
| edit/prepare/publish | 简单更新可选择安全 commit request（批准后） | 事务/发布边界、多用途、显式生命周期 |
| 手工 Standard recipe 装配 | 普通 offscreen/窗口用可选 forward renderer，自定义流程保持原路径 | 允许接入任何已支持的技术及 graph |
| 多个 poll/try_take | 通过文档和可选调用方 helper 统一使用方法 | 不强制新的异步 executor 或 scheduler |

不可大面积自动替换所有示例；原有精细用例有教学和回归价值。以一两个独立消费者及已有 viewer 场景证明改造收益，再按使用场景渐进迁移。公开 API 的弃用、删除或不兼容变更须维护者确认及正式版本计划。

## 8. 实施任务队列（提案编号，不是仓库正式路线图）

| ID | 优先级 | 前置 | 最小交付 |
|---|---|---|---|
| API-00 | P0 | 无 | HEAD/契约/真实调用链/准确签名/基线测试；维护者决策 |
| API-01 | P1 | 00 | 无窗口 GPU 教程；证实必要后加入 buffer 初值请求，并保持原异步语义 |
| API-02 | P1 | 00 | Slang Program 便利入口及新旧路径等价测试 |
| API-03a | P1 | 00 | Material 描述符与必要名称查询、标准参数示例 |
| API-04 | P1 | 01、03a | mesh 上传（如需）及 scene/view 最小消费者 |
| API-05a | P1 | 00 | 复用现有 graph 诊断契约和独立样例；不重复 115/118 |
| API-03b | P2 | 03a | 可选 commit request；需安全的候选身份和生命周期证明 |
| API-06a | P2 | 03a、04、05a | 可组合 Standard 协调器，保留 recipe |
| API-06b | P2 | 06a | offscreen 独立渲染及表面呈现样例；持续复用 graph execution |
| API-05b | P2 | 05a + 真实场景 | 经授权增量录制接口；无未声明访问 |
| API-07 | P1/P3 | 逐项更新 / 真实异步需求 | 独立消费和打包文档每阶段更新；异步适配延后 |

版本内安排见[单版本开发顺序](#单版本开发顺序)。06a 的前置约束适用于实现，目标用法随 00 评审。

## 9. Codex 每次阶段交付模板

```text
任务：API-xx
实际仓库及 HEAD：
本次授权范围：
对应现有设计条款/正式任务：

1. 已有接口和问题（真实调用链）
2. 实现或拟新增的 public API（真实签名、头文件、所有权/错误/线程）
3. 修改内容及兼容/迁移
4. 真实调用方使用示例（编译结果）
5. 测试证据表：命令 | 环境/后端 | 结果 | 证据位置
   分别记录 CPU、模拟、软件驱动、真实 GPU、浏览器、安装消费者
6. 未验证项、风险、需要维护者决定的偏离
7. 后续任务及依赖
是否可进入下一项：是 / 否（理由）
```

阶段报告中具体列出受影响文件，不虚构命令、结果、平台运行或性能指标。参考已有日志与验收文件的组织方式，未获授权不新增过程文档堆积。

## 10. 可直接交给 Codex 的首次任务 Prompt

```text
你正在维护 synchronized/granit。请阅读我提供的
docs/plans/public_api_implementation.md，将其视为候选实施规范，而非已批准的正式版本路线图。

目标：让 Granit 在 Caors / Granit / Gneiss 三项目协作中保持清晰职责，
同时可以作为独立 C++ 图形与渲染库方便使用。优先在现有 public API
之上做有限、可组合的便利层，不重写 GPU、Render Graph、Shader Program
或 Material 快照模型，也不引入新的 Window、World、Asset、Job、Scheduler。

本次只执行 API-00。先读取仓库 AGENTS.md 及全部相关设计契约、
现有计划、公开头文件、model_viewer、独立消费者和 CMake/CI。
基线为 7d6d30469f74af1e8463b655c45b335a709c0053，但以实际源码为准；
如果有差异请先解释，不要回退或覆盖已有改动。
梳理四条真实使用链路，对照三个目标程序，提前评审 06 的使用方式，
给出准确的候选 C++ API 签名、
所有权与生命周期、返回值和错误、测试及迁移计划。
优先复用已经存在的能力；对于不值得新增的便利接口明确建议不实现。

保留 instance.poll、submit_receipt 的接纳语义、close/drain、图访问声明、
shader 验证及版本、material 的 prepare/publish/current 和旧快照机制。
不能自动重试接纳不明的工作、偷偷阻塞/提交/呈现或绕过验证。
不得修改公共接口、正式 v0.77.0 范围、Caors pin、其他仓库或发布流程。
运行当前环境可运行的基线测试，如实记录未运行项，不虚构平台结果。
按文档第 9 节模板输出审计和下一阶段计划，等待我确认再实施。
```

下一轮在维护者确认 API-00 后，将末段换为指定 API-xx 的实施授权，且只实施该任务。若确认签名与本文件候选不同，以经评审后的契约和现有源码命名为准。

## 附录 A：依据与限制

本提案依据前次对三个项目边界、Gneiss 协作架构及 Granit 最新源码的分析，本次重新核对了 main 提交及关键公开头。关键位置：

- [Granit 基线提交](https://github.com/synchronized/granit/commit/7d6d30469f74af1e8463b655c45b335a709c0053)
- [GPU device.h](https://github.com/synchronized/granit/blob/7d6d30469f74af1e8463b655c45b335a709c0053/include/granit/gpu/device.h)
- [Shader source.h](https://github.com/synchronized/granit/blob/7d6d30469f74af1e8463b655c45b335a709c0053/include/granit/shader_tools/source.h)
- [Rendering material.h](https://github.com/synchronized/granit/blob/7d6d30469f74af1e8463b655c45b335a709c0053/include/granit/rendering/material.h)
- [Render Graph graph.h](https://github.com/synchronized/granit/blob/7d6d30469f74af1e8463b655c45b335a709c0053/include/granit/render_graph/graph.h)
- [model_viewer](https://github.com/synchronized/granit/tree/7d6d30469f74af1e8463b655c45b335a709c0053/examples/model_viewer)
- [v0.77.0 原始建议计划](https://github.com/synchronized/granit/blob/7d6d30469f74af1e8463b655c45b335a709c0053/docs/plans/v0.77.0.md)

本轮仅整理实施文档，未在 Granit 工作树实现、编译或验收新增 API，未修改运行时代码或正式发布计划。接口命名、阶段优先级、非阻塞请求的具体完成形态由本文提出待确认的选择；尤其 forward renderer 的输出是已准备 recipe 而不是承诺可立即提交的帧，避免与现有 graph 分配、导入绑定和 submission 契约冲突。
