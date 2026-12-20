<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 公共 API 使用与验收

[设计索引](README.md) · [架构与公共边界](architecture.md) · [实施清单](../plans/implementation.md)

从调用方要完成的工作开始评审。跨模块问题见[使用侧清单](../plans/public-api-review.md)。本文以 C++ GPU Core 为起点，设备初始化与队列检查已提供公开入口。已提供[缓冲区、纹理和视图请求与借用](gpu/resource-api.md)和提交观察类型，可通过[命令录制](gpu/command-recording.md)提交真实工作。B01/B02 已确认的名字沿用架构表，
已确认公共 C++ API 直接使用 [Caors 类型](caors-integration.md)。设备用法见[当前入口](gpu/device-api.md)。

宿主端另见 [Shader Tools 公共 API 草案](rendering/shader-tools-api.md)，
分别评审独立应用与 Gneiss Cooker 的调用路径。

## API-00 使用侧评审稿

[单版本计划](../plans/public_api_implementation.md#单版本开发顺序) ·
[实测基线](../records/acceptance.md#api-00-使用侧基线) · [组件与链接](../reference/modules.md)

三个程序见[无窗口示例](../guides/headless.md)。以下片段只展示关键调用。
独立示例只使用公共入口，故障注入和像素断言留在 tests。

### 程序一 · 无窗口上传与读回

只链接 `granit::gpu`。[查看器](../../examples/model_viewer/viewer.h)将顶点和索引写入
同一缓冲区，依序申请、移交所有权、录入两次上传、结束批次、提交并观察完成。
批量路径继续保留。对单个小缓冲区，[设备入口](../../include/granit/gpu/device.h)
已允许在同一个编码器中先写后读。

```cpp
auto pending = d.request_buffer({4, gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst});
// 宿主推进 instance，pending.try_take() 成功后保留 buffer 所有者。
auto encoder = d.create_command_encoder();
// 检查每步结果。bytes 为四字节，upload_buffer 在返回前复制。
auto written = encoder.value().upload_buffer(buffer.ref(), 0, bytes);
auto read = encoder.value().read_buffer(buffer.ref(), 0, 4);
auto commands = std::move(encoder.value()).finish();
auto receipt = d.default_queue().submit(commands.value());
```

只有取得所有者后才记录上传，不能将创建成功当作初始化完成。
仅本地可复用且原因可恢复时有限重试。已消耗或接纳不明时不重放，已接纳后检查
`download->status()` 的终态。浏览器每次让出事件循环，关闭后持续推进到排空并核对故障。
暂缓新增初值请求。现有 `request_buffer(desc, debug_name)` 的第二参数可写成 `{}`，
直接叠加 span 重载存在歧义。独立请求若自动提交还会改变调用方对批次和重试的控制。

### 程序二 · 自定义图

只链接 `granit::render_graph`。从[图消费者](../../tests/packaging/gpu/graph_case.h)
提取两步。创建四字节临时缓冲区，清零 Pass 声明完整覆盖并记录 clear_buffer，
下载 Pass 读取清零后的版本，声明 side_effect 并记录 read_buffer。

```cpp
auto definition = std::move(builder).finish();
auto plan = definition.value().compile();
rg::execution run(std::move(plan.value()), rg::allocation_tracking::enabled);
auto started = run.begin(d, {}, budget);
auto ready = run.poll(d);
// 只在成功且为 true 时提交，未就绪时交还宿主推进。
auto sent = run.submit(d);
```

05a 保留 builder、计划和执行三段。先核对 pass_decisions，再核对 allocations。
图自身错误与成功返回的提交回执分开判断。故障测试覆盖无读者裁剪、缺失导入、
预算不足和回滚。无需新增录制接口。04 的几何上传沿用 geometry_buffer、geometry
和已有 mesh，先验证一个无外部资产的三角形及两个独立 view，按需再评估上传助手。

### 程序三 · 标准前向渲染

链接 `granit::standard`，命名空间沿用 `granit::rendering`。采用方案 C。应用持有共享的
[forward_renderer](../../include/granit/standard/forward/forward.h)，每个视图独占一个
只移动的 `forward_view_state`。共享配置保存设备队列、着色器库、色调映射和环境光。
状态独立保存准备工作和阴影缓存。无需视图 ID 注册表。

设备线程从已经消费快照的 view生成绘制列表、阴影计划和天空方向。
相机参数和矩阵取自同一视点，矩阵使用零到一深度，水平移轴时由前向渲染器保守扩大阴影视锥。
begin 返回后即可释放输入及原视图。未取走本轮结果时，重复开始返回 not_ready。
宿主推进实例，分别对各状态调用 try_take，无需等待另一个视图。
交付 forward_recipe 后按原有定义追加自定义通道、实例化和构建。图执行及窗口呈现仍由宿主控制。

状态持有配置，移动不使等待失效，销毁协调器不影响已经开始的工作。原地修改几何、
更换配置或设备前调用 invalidate。已提交的资源仍按设备规则退休。
首版限定一个方向光、环境和天空、RGBA16F 场景和色调映射。其他光照和后处理组合
保留手工 recipe 路径。不得假设任意跨帧计划或图执行都能复用。

#### 通用视图与前向状态（已确认）

保留方案 C 的共享配置和独占状态。调用方用一个通用 `view` 表达本次观察，
用一个长期保留的 `forward_view_state` 接收异步结果。两者可以放在宿主的同一对象中。
本轮不增加 `forward_view`，不拆分 `granit::rendering` 命名空间。下表按链接组件划分。

| 归属 | 职责 | 有效期 |
|---|---|---|
| 宿主 | 控制相机、选择快照和输出目标、推进设备、执行图及呈现 | 由应用决定 |
| Rendering | `camera` 描述位姿和投影，`viewport` 描述像素区域 | 输入值，更新时复制 |
| Rendering | `visibility` 持有快照、可见对象及 LOD 需求 | 至下一次成功更新或销毁 |
| Rendering | `view` 组合相机、有效视口、派生矩阵和只读可见性结果 | 可反复更新，每次保留一份一致结果 |
| Standard | `forward_input` 借用已更新的视图，携带光源、阴影和曝光设置 | 仅到 `begin` 返回 |
| Standard | `forward_renderer` 共享配置，`forward_view_state` 独占准备工作与阴影缓存 | 每个逻辑视图单独保留状态 |

两个窗口即使使用同一相机也可以独立调整尺寸、停帧和关闭。哪个状态继续使用由宿主决定，
不按相机地址、窗口句柄或临时视图地址查找。通用视图不依赖 Standard，也不持有设备资源缓存。
通用管线的历史仍由[管线实例](rendering/render-pipeline.md)管理，避免复制到前向状态。

**调用片段。** 每个逻辑视图长期保存 `state`，可按帧创建或复用 `view`。以下仅展示一轮启动，省略错误上报。

```cpp
// source 是已发布快照，output 描述这次输出的像素尺寸。
auto updated = view.consume(source, camera, output);
if (!updated)
  return;
auto started = renderer.begin(device, state, {.scene_view = view, .sun = sun});
if (!started)
  return;
```

宿主继续推进，在设备线程调用 `state.try_take(device)`。空结果表示等待，终态只消费一次。
准备期间可释放或更新原视图，不能让下一帧的参数混入本次结果。若另行向图构建传入
`frame.scene_view`，须保证它与本次准备匹配且在构建期间有效。输出尺寸或格式已变化时，
放弃过期结果并按新目标重新准备。重复启动、状态移动和主动失效沿用上节契约。

**从现有调用迁移**

1. 将[原 view](../../include/granit/rendering/scene.h) 的 `consume(snapshot, frustum, eye)`
   和查询接口移至 `visibility`。绘制列表与 `demand_source` 直接读取它。通用 `view`
   在内部使用同一实现，公开只读结果，避免重复剔除。更新失败时整份旧结果保持有效。
2. 通用相机使用 Caors 数学类型，支持透视、正交和水平移轴。由位姿、投影参数和有效视口
   推导零到一深度矩阵及视锥。拒绝退化基向量、非法裁剪距离和不可逆投影。
   Standard 从同一视锥计算各级阴影覆盖，保留独立阴影规划能力。主视图外的投影物仍从
   完整快照选取。移除前向输入中重复的 `camera` 和 `view_projection`。
   [查看器](../../examples/model_viewer/viewer.h)只指定留给面板的移轴量，无需手调阴影宽高比。
3. 使用目标像素尺寸作为默认全幅视口，沿用 `frame` 的输出尺寸、格式及宿主维护的身份。
   零尺寸时宿主跳帧，直接提交无效尺寸则拒绝。首轮只接受全幅，拒绝其他矩形。
   子矩形需要验证双后端视口、裁剪、清除和后处理写入范围后再开放。
   渲染图只处理资源和访问，GPU 只接收光栅化参数及着色器数据。
4. 一次迁移公共头、安装导出、调用方、测试和指南。现有 `view` 语义改变属于源码破坏性变更，
   不保留同名旧入口。同步核对 `frame.scene_view`、LOD 反馈和手工组合路径。

**取舍与验收**

保留现状改动最少，但每个前向调用方都要协调剔除、投影和阴影。
将状态包进 Standard 的 `forward_view` 可以少传一个参数，代价是将可随时释放的观察数据
与必须跨帧保留的设备状态绑定。两者分开，允许宿主自行组合。按
[API-06](../plans/public_api_implementation.md) 的安装消费者和示例路径验证以下行为。

- 同一快照、不同视点的可见集与 LOD 独立。非法更新保留原结果，更新成功后旧借用失效。
- 透视、正交、移轴分别比对剔除边界、天空方向和阴影覆盖。全幅输出对照手工组合结果。
- 两个状态交错准备，释放原视图、移动等待中的状态、单独失效和调整尺寸均不干扰另一视图。
  检查设备不匹配、重复启动、失败恢复及过期输出丢弃。
- 仅链接 Rendering 可使用视图和可见性。链接 Standard 的安装消费者覆盖异步取回和图执行。
  桌面 Vulkan 与浏览器 WebGPU 的渲染回归放在测试目录。

### 两条准备链路

**02 宿主 Program。** [标准编译器](../../tools/shader_compiler/main.cpp)显式指定入口和规则，
继续使用 analyze、resolve、plan、compile。对一次性无条件初次导入，在
[build_session](../../include/granit/shader_tools/source.h) 增加以下成员，目标使用 target_profile。

```cpp
build_result<program_artifact> compile_program(std::span<const std::string_view> roots,
                                               std::span<const target_profile> targets);
```

同步、创建线程专用。借用输入至返回，调用 analyze(roots)、resolve(catalog, {})、
plan(shader, {"default", {}, targets}) 和 compile(plan)，逐步原样传递错误。
拒绝歧义、空目标及缺失工具，不尝试推断条件或回退到单目标。完整路径保留历史、
泛型和缓存。双目标分别比较入口、反射、依赖及制品，运行库不得链接宿主工具。

**03a 材质。** [模板入口](../../include/granit/rendering/material.h)的九个位置参数改为
material_template_desc。binding 和 group 默认均为零。成员如下。

```cpp
static material_result<material_template> create(material_template_desc desc);
material_result<parameter_id> find_parameter(std::string_view name) const;
```

名称只在主模板的逻辑声明中精确查找，数值与资源共用唯一名称，未知名返回
invalid_parameter。按 ID 查询 parameters 或 resource_parameters 区分类型，跨 Program
按 ID 映射。模板构建深复制借用字段。迁移全部位置参数调用并移除原签名。
标准表面使用现有稳定 ID，先验证基础色、金属度、粗糙度打包，暂不新增材质模型。

保留 edit → prepare → prepared_material::poll → publish → current。持续资源由实例保活，
临时绑定由宿主保活至发布。准备期间沿用旧快照，编辑使旧候选过期，发布失败不覆盖旧值。
03b 复用同一候选的身份和修订检查。普通路径调用 `try_publish(device, candidate)`
推进并发布，避免重复管理轮询、发布和读取快照。无需新增请求类型或保存实例裸指针。
测试重复 ID、跨设备、候选交错和多用途同时发布。

## API-07 可选协程适配

Gneiss 是已明确的目标宿主。按 v0.280 的 GAF11、GAF12 和 EX01、03、07、10、12、
15、17，宿主拥有执行器、作用域和事件循环。Granit 只负责把已有操作的终态交给
等待者。独立应用继续使用[直接推进](../guides/headless.md#在事件循环中推进异步操作)。
遵循 [Caors 集成约束](caors-integration.md)，不要求 GPU Core 链接 Async 或 Jobs。

### 调用方式

[安装消费者](../../tests/packaging/caors_async/main.cpp)演示完整调用。下方省略宿主错误处理函数。
宿主在设备线程持有 `granit::integration::gpu_async`，借用宿主的 Caors scope。
任务在宿主的渲染执行器上启动。第一批只接收可独立保活的操作。

```cpp
auto request = device.request_buffer(desc);
auto pending = async.watch(std::move(request));
if (!pending)
  co_return handle_registration_error(pending.error());
auto observed = co_await std::move(*pending).observe();
if (!observed)
  co_return handle_wait_error(observed.error());
if (!*observed)
  co_return handle_request_error(observed->error());
use_buffer(std::move(*observed).value());
```

- `watch(gpu::request<T>&&)` 成功登记后移入请求，失败时调用方仍可直接取值。
  登记返回 `caors::result<caors::unique_operation<R>, caors::submit_error>`，
  其中 R 为 `caors::result<T, gpu::request_error>`。保留阶段、预算和后端诊断。
  用一个入口覆盖设备、资源等请求，避免逐个复制创建函数。
- `watch(const gpu::submission&)` 和 `watch(const gpu::readback&)` 各保存一个副本，
  R 分别为 `caors::result<void>` 和 `caors::result<gpu::readback_data>`。
  调用方先检查接纳结果，只为实际返回的观察者登记。接纳不明时禁止重放。
  提交成功与回读成功独立判断。
- 等待失败保留 Caors 的取消或许可不足等原因。登记成功后，即使等待者退出，
  生产端仍负责取到终态并释放无人领取的结果。取消等待不会撤销已接纳工作。
  需要直接控制请求取消的调用方可保留原请求并自行推进。

### 推进与退出

宿主每轮在设备线程调用一次 `instance.poll()`，再调用 `async.poll(limit)`，
轮转检查最多 limit 个登记项。取到终态才设置 completion，随后由宿主有界推进
渲染执行器。适配器不重入设备推进，不阻塞线程，不创建工作线程。Web 每轮让出
事件循环。执行器决定任务恢复位置，宿主保证设备操作留在设备线程。

停止业务帧后先停止登记并请求取消等待，再请求设备域关闭。继续推进设备、生产端和
执行器，直到登记项清空、相关作用域排空且设备域 drained，另查关闭错误。最后释放
适配器和执行设施。作用域关闭只限制新登记，不能替代 GPU 排空。

[现有操作表](../guides/headless.md#在事件循环中推进异步操作)中的其余路径保留显式推进。
材质发布和前向准备可能触发上传，还依赖实例修订或视图失效。阴影缓存和图执行需要
区分准备就绪与实际提交。拾取在取值时需要有效场景。暂不把这些借用存入跨帧协程，
也不自动提交。Jobs 可用于 CPU 录制和依赖编排，CPU 任务结束后仍须观察 GPU 提交。

## 今天能调用什么

[现有消费程序](../../tests/packaging/gpu/main.cpp)验证下列两个查询。
通过 `find_package(GranitGPU CONFIG REQUIRED)` 导入包，链接 `granit::gpu`。
检查通过表示编译选项和运行库符合预期，不能据此判断机器上是否有可用设备。

```cpp
#include <granit/gpu/backend.h>

int main() {
#ifdef __EMSCRIPTEN__
  constexpr auto expected = granit::gpu::backend::webgpu;
#else
  constexpr auto expected = granit::gpu::backend::vulkan;
#endif
  return granit::gpu::compiled_backend() == expected && granit::gpu::runtime_version_matches() ? 0
                                                                                              : 1;
}
```

[设备消费者](../../tests/packaging/gpu/lifecycle.cpp)独立验证默认创建、按能力选择、
限制不满足后的重试、队列归属与设备独立关闭。运行方式见[构建指南](../guides/build.md)。

M1 复审还覆盖首次启动退出、取值后重复调用、移动、超限后重选和局部关闭。
独立消费者从 `request_error::issue` 决定是否重新选择，从 `first_fault()` 和
`device_lost()` 识别故障，只有 `drained()` 为真才撤销事件源。
独立消费者在两端通过 `submission.status()` 检查单项结果，通过 `queue.reached()`
检查连续成功前缀。使用[提交回执](gpu/resource-api.md#调用方如何决定重试)决定能否重试，
通过[回读观察](gpu/memory-transfer.md#基础上传与回读)取得 CPU 数据并核对内容。

M2 的[着色器模块请求](rendering/shader.md#033-从目标代码请求模块)接受与设备匹配的目标代码。
输入借用只到请求返回，结果通过同一实例推进。调用方可区分目标不匹配和无效代码，
并从 `request_error::line` 和 `column` 读取浏览器报告的首个错误位置。

[显式绑定](gpu/binding-pipeline.md#显式绑定的调用路径)提供布局、绑定组和管线布局请求。
可先查询设备绑定限制，按声明建立绑定关系。绘制和分派见[通道调用](gpu/command-recording.md#通道录制与提交检查)。

[渲染图定义](rendering/render-graph.md#100102-从导入资源开始)通过同一个包提供的
`granit::render_graph` 使用，支持无设备声明逻辑版本和设备线程预检导入。

[几何与网格](rendering/render-scene.md#120122-几何与网格)使用 `rendering` 组件中的 `granit::rendering`，
通过类型化描述共享顶点和索引缓冲区。
[材质](rendering/material.md#123126-从参数到-uniform)由 CPU 实例编辑，异步准备后在设备线程发布。
[场景与视图](rendering/render-scene.md#131138-增量快照与可见性)共享已发布的不可变版本。

使用[标准材质](rendering/material.md#150-标准材质与自定义-slang)、
[Forward 配方](rendering/render-pipeline.md#172-标准-forward-pbr-配方)或 Canvas 时，
链接 `standard` 组件中的 `granit::standard`。它传递通用框架，仍使用
`granit::rendering` 命名空间。只实现自定义特性时可以单独链接通用框架。

需要查明已释放的纹理为何仍占用预算时，可以从录制命令或提交完成点检查
[资源与保活路径](diagnostics-testing.md#200201-资源与保活路径)。只需要固定容量的输出数组。

## 先走通一个离屏工具

一名工具开发者要把一张离屏三角形读回 CPU，检查像素后退出。默认路径不需要
Window、Surface、Frame、SDL3、Jobs 或后端 SDK。调用方可以在每次宿主事件中做以下工作。

| 调用方的动作 | 成功时能观察到什么 | 出错时需要作什么决定 | 最早验证 |
|---|---|---|---|
| [启动设备请求](gpu/device-api.md) | 等待时能返回宿主，成功后能取得设备、实际限制和默认队列 | 区分没有匹配设备、必需能力缺失、初始化失败 | 013–016 |
| [创建资源和视图](gpu/resource-api.md) | 能移动所有权，把借用交给录制函数 | 资源无效时修正参数，跨设备引用在使用点失败 | 030–031、039 |
| [录制与提交](gpu/command-recording.md) | 一次性命令移交后有可追踪的提交 | 确认命令是否仍有效，接纳不明时停止重提 | 017–022 验证底层，040–043 验证公共录制 |
| [观察提交](gpu/submission-retirement.md#017020-从调用方观察一次提交) | 保留一份结果用于 UI，另一份等待回读。单项与连续前缀可以分别查询 | 单独停止等待、识别失败和退出清理。丢弃观察者不撤回提交 | 017–020 设计与内部验证，040–048 公开消费 |
| [上传与回读](gpu/memory-transfer.md) | 上传源可按契约复用，读回的像素可与预期比较 | 单独判断 GPU 完成、读回交付和像素是否正确 | 044–047 |
| [停止并排空](gpu/submission-retirement.md) | 不再绘制也能知道何时可释放宿主设施 | 超时保留清理路径，设备丢失单列 | 021–025 |

第一份消费程序只需完成设备启动和退出。后续使用同一条路径增加资源、录制、绘制和回读。
在 047 再换成已知输入的计算任务，检查上述步骤没有隐含呈现依赖。完整独立应用由 180 汇总。
每个阶段只要求当前可用的能力，不能提前假定后续操作已经存在。

## M2 使用侧复审

复审基线为 `b6267bd5`。Windows Clang 共享安装消费者复现了两处问题。同一条命令
交给其他设备和关闭后的原队列时回执完全相同。无绑定计算管线能创建，却没有合法的
分派入口。以下为修订契约，验收以[独立消费者](../../tests/packaging/gpu/lifecycle.cpp)
与[可控后端](../../tests/gpu/mock/lifecycle_test.cpp)为准。

- [提交回执](gpu/resource-api.md#调用方如何决定重试)保留互斥的 `submit_status`，
  用 `submit_issue` 和 `caors::error` 补充失败原因。只按处置判断命令能否再用。
  同一调用方要能区分换队列、停止、等待进度、释放内存及补交写入。
- [管线创建](gpu/binding-pipeline.md#从入口创建管线)前可查询 `device.pipeline_limits()`。
  独立布局可描述多个组。超出录制能力的组合在创建管线时返回 `unsupported`。
  计算空布局调用 `encoder.dispatch(kernel.ref(), 1)`，单组布局必须传组。
  交叉测试漏传、多传、失效借用及各轴上限。
- 保留独立的 `observer` 与 `download`。只取数据时可仅保留后者。
  每条命令一次回读，第二次请求不撤销第一次，批量读取需求留给 076。
- 055 在录制和提交时检查取得资格。资源表保活不能替代资格验证。
  先录制再取消、重配或换窗口时拒绝旧命令，报告过期原因并验证不会重放。

### 从 M3 起先评审调用路径

在实现前提交同一份[呈现设计](gpu/presentation-api.md)，包含宿主流程、候选声明、
失败后下一步、所有权与线程表、独立消费者的可观察断言。先用现有公共类型核对示例，
把缺少的能力写入草案。若实现暴露了新限制，先修正契约和示例，再实现并回验。
签名能编译、实现能链接、真实平台通过分别记录。

### M3 使用侧复审

[双窗口宿主](../../tests/packaging/gpu/lifecycle.cpp)需要分别保存两条交换链和各自的关闭进度，
只需一台设备和一个实例推进入口。替换左侧 Canvas 后，宿主可以通过旧 Surface 查询失败
识别失效，右侧沿用原设备。原生窗口由宿主在对应 Surface 排空后单独销毁。

最容易误用的是[队列暂忙](gpu/presentation-api.md#共享队列暂忙)。提交前保留命令，
提交后只保留图像和完成点。两者都可能返回 Caors `pending`，调用方还需检查操作回执。
[延迟清理测试](../../tests/gpu/mock/lifecycle_test.cpp)分别从这两个位置恢复，并核对后端调用次数。
各平台验证范围见 [M3 实施清单](../records/acceptance.md#m3-帧与呈现--gfpgwp)。

## 每项公共能力如何评审

1. 写出一个具体调用方、最短成功路径和一个必须由调用方处理的失败。注明示例中哪些函数
   由宿主提供。先检查能否删掉重复配置、隐藏依赖和无意义的中间对象。
2. 从代码逐步核对谁保留输入、哪个调用取得所有权、何时能重用或释放，哪一步需要返回事件循环。
   失败后写清可重试、须重建或仍需清理的对象。不得要求用户解析日志来决定下一步。
3. 在实现前比较默认路径与高级路径。高级选项应解决具体场景，如硬性能力约束。
   重要使用模型、平台取舍和所有权变更先由用户确认。候选代码只供评审。
4. 实现后把同一场景写成独立消费目标。GPU 消费者只链接 `granit::gpu`，只通过公开头调用，
   不包含 `src/`、模拟后端或私有编译定义，不直接调用 Vulkan/WebGPU。宿主测试框架可以
   比较结果、安排事件和限制运行时间。无法通过公共操作触发的故障另由内部测试补足。
5. 记录消费者源码、构建方式、目标平台、实际输出、失败路径和缺口。可从
   [现有安装消费者](../../tests/packaging/gpu/main.cpp)扩展。迁移安装及完整分发矩阵由 213 复核。

## 怎样判定完成

| 结论 | 证据 | 仍有的边界 |
|---|---|---|
| 设计已评审 | 调用样例、失败与清理、取舍和已确认的决策 | 草案不能作为可调用接口写进 Reference |
| 内部实现已验证 | 内部测试或模拟故障的可复现结果 | 不能据此宣称用户可以调用 |
| 公共功能已验证 | 独立调用方编译、链接、运行成功，能从公开结果处理失败 | 只覆盖已运行的场景与平台 |
| 集成已验证 | 指定后端实际执行和业务结果，注明设备、环境及缺测项 | Node 上的模拟结果不覆盖浏览器 GPU |

纯内部任务只验收其内部责任，指出由哪个公共场景检验效果。面向用户的任务如果只有内部证据，
在实施清单中保留未验证部分。一个消费者可覆盖多项任务，逐项说明它实际观察到了什么。
独立安装、公共调用与真实设备可以共用一次运行的证据。

## 使用侧评审结论

**建议保留整体方向，分阶段解决下列问题后再定稿。** 首先验证设备启动和退出。
提交和资源的细节可随对应任务验证，不阻塞无关的内部工作。

| 最迟处理点 | 原调用流程的风险 | 建议与验证方法 |
|---|---|---|
| 首个公开 Caors 签名 | 安装测试会把必要的 Base 依赖和静态宏判为泄漏 | 按[接入要求](caors-integration.md)验证公开依赖。保留对无关组件的拒绝。 |
| 013–015 | 旧草案把推进入口放在可丢弃请求上，退出时可能失去清理入口 | [当前方案](gpu/device-api.md)由宿主持有 Instance，`poll()` 统一推进，`try_take()` 只交付。验证启动即退出、取消后迟到和失败重试。 |
| 014–016 | 为指定一个大小限制就要手动管理三层对象 | 默认路径接受描述。仅在应用要检查候选能力时拆开步骤。两条路径使用相同限制，核对实际启用值。 |
| 016 | 把队列和设备分开交给应用，容易误以为两者独立拥有 | 设备接管后再借用默认队列。核对移动后有效、关闭后拒绝、旧代不复活。 |
| 021–025 | 一次性错误结果已取走，调用者无法知道何时能释放宿主设施 | 按[关闭草案](gpu/device-api.md)分别观察错误和排空。注入先失败后完成清理的序列。 |
| 030–031 | 示例把测试用的移动、重置和有效性检查都放在常用路径 | [普通录制函数](gpu/resource-api.md)只接收 Ref。另测提前释放 Owner、旧借用失效、既有 View 仍可用。 |
| 040–043 | 拒绝分支把已消费命令也传入重试处理，多个布尔值易误读 | 按 `submit_status` 区分接纳和三种拒绝或不确定结果。仅可复用拒绝保留原命令。 |

已实现设备入口的[独立消费者复审](gpu/device-api.md#独立消费者复审)记录了关闭时漏报故障的修复、
同一 Adapter 再次请求的差异及错误分类问题。上述验收要求保留，不能用正常退出代替异常路径。

### 为什么推荐统一的非阻塞入口

默认请求和按能力选择共用显式 Instance，简单路径跳过 Adapter。两条路径都可在宿主事件中推进。原生一次性工具也要处理等待，
但不必维护平台专属的同步错误路径。另设阻塞入口能缩短原生示例，却不能覆盖浏览器宿主。
首轮建议只验证一种推进方式，比较立即完成与跨事件完成的调用代码，再评估原生便捷入口。

### 本轮证据边界

用安装的 Caors 0.13.0 在隔离 CMake 工程中让一个接口目标传递 `caors::base`，
可执行程序只链接该接口目标。Windows Clang 共享和静态、Emscripten 静态（Node）
均编译、链接并运行通过。检查了静态宏、`std::optional<caors::result<T>>` 的等待和值提取、
只移动载荷、带自定义错误的 `caors::result<T, E>`、错误分类和值以及 `caors::result<void>`。
载荷使用测试对象。该试验没有调用候选 GPU 函数，也未验证跨 Granit 动态库传值和安装导出。
