<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 渲染管线与视图

[目标设计](../README.md) · GRP。以下为重建契约，具体签名和实现以各任务验收为准。

## 管线与特性

- GRP01：原 Gneiss 通用 Pipeline Framework 下沉 Granit
- GRP02：Gneiss 不重复实现通用 Pipeline Framework
- GRP03：Renderer 与 Render Pipeline 分离
- GRP04：Render Feature 与 Render Technique 分离
- GRP05：Render Feature 与 Graph Pass 分离
- GRP06：一个 Feature 可以生成多个 Pass
- GRP07：Render Pipeline 采用组合式架构
- GRP08：不强制使用 Renderer 继承层级
- GRP09：标准 Pipeline 作为可复用组合配方
- GRP10：Feature 组合必须验证输入输出兼容性
- GRP11：支持类型化 C++ Feature
- GRP12：复用 Caors 类型擦除基础设施

## 渲染技术

- GRP13：首版不强制 Meta Feature Registry
- GRP14：Definition 与 Device Runtime State 分离
- GRP15：View State 与 Execution Data 分离
- GRP16：Feature 可按实际需要拥有持久状态
- GRP17：继承 Graph Blackboard 设计
- GRP18：Blackboard 具有明确构建期作用域
- GRP19：Blackboard 不作为全局 Service Locator
- GRP20：Blackboard 不替代资源访问声明
- GRP21：首版不重复建立复杂 Feature DAG Scheduler
- GRP22：GPU Pass 排序由 Render Graph 负责
- GRP23：Forward PBR 作为首版标准管线
- GRP24：Forward+ 作为后续扩展
- GRP25：Deferred 作为可选渲染技术
- GRP26：不冻结所有管线必须共享的 GBuffer
- GRP27：GPU Driven 与光照管线正交
- GRP28：通用 Light Data 与具体 Lighting Algorithm 分离

## 输出与扩展

- GRP29：光照单位及颜色语义明确
- GRP30：Shadow 作为可组合独立 Feature
- GRP31：Shadow Cache 具有明确失效契约
- GRP32：Environment Map 独立于具体 Pipeline
- GRP33：IBL 优先支持离线预计算
- GRP34：统一 Linear HDR 工作流程
- GRP35：明确 Texture Color Space 与数据语义
- GRP36：Exposure、Tone Mapping 与 Output Transform 分离
- GRP37：Post Processing 采用 Feature 组合
- GRP38：View History 具有独立生命周期
- GRP39：Temporal History 具有明确失效条件
- GRP40：Canvas 不依赖 PBR Scene
- GRP41：Text Rendering 不等于完整 UI 系统
- GRP42：Debug Draw 作为通用渲染设施
- GRP43：Gneiss 保留 UI、Editor 和 Gameplay 交互
- GRP44：退役固定 Pipeline Stage Callback 扩展方式
- GRP45：移除 Scene 对具体 PBR 的必需依赖
- GRP46：Lighting 不负责固定 Forward Graph 组织
- GRP47：Tone Mapping 从 Lighting 职责中分离
- GRP48：Pipeline Profiling 不固定为少数预定义阶段
- GRP49：继承原 RND 通用渲染设计而非重新实现
- GRP50：Gneiss 保留项目渲染策略及领域 Feature

## 实施

Definition → Device Instance → View State → Execution。Feature initialize/prepare/build/shutdown，record 同步。构建期 typed blackboard 传递逻辑版本，Graph 声明真实访问。Forward PBR 首版，Forward+ 后续，Deferred 可选。View History 在 cut/resize/projection/pipeline/device epoch/销毁时失效。光度单位 directional lux、point/spot candela。linear sRGB HDR、手动曝光、filmic tone mapping、避免重复 gamma。环境离线预计算优先。Canvas/Text/Debug 独立于 PBR。

## 退役与验收

退役固定阶段 callback、Scene→PBR 依赖、固定 FXAA 开关。Lighting 不组织 Forward Graph 或 Tone Mapping。验证多 View、离屏、自定义 Feature、资源声明、历史失效、跨后端输出及通用计时。未编译。

## A04.7 View Scheduling 与 View State 边界

Render View 的调度频率不等同于 Logic World 的 Render Extraction 频率。多个 View 可以消费同一不可变 Render Snapshot，并具有独立的 Camera、Target、View State 与 Temporal History。View 未执行或暂不可呈现时，不要求重新提取 Logic World。恢复执行时按自身 History 失效规则处理。共享 Render Snapshot 不意味着共享 View History、Culling Result、Acquired Image 或 Submission Retention。

## GRP10–22、38–39 管线尚未就绪时的处理

Feature 在 prepare/build 阶段解析本次所需的兼容组合，record 只使用已备妥的输入。每个兼容创建键复用已有请求，连续多帧观察 Pending 不重复发起相同在途创建。撤回一个 View 的等待不能取消其他 View 的需求。候选晚到后在下一次合法准备边界复核。已冻结的执行数据不被异步回调改写。

| 情况 | 本次执行决定 |
|---|---|
| 已就绪且兼容 | 固定到本次 Draw 或 Pass，记录实际资源访问。 |
| 可选 Draw 等待中或失败 | 按上层策略使用已就绪且兼容的替代组合，或跳过并记录原因。不得同步等待或递归触发替代 Pipeline 创建。 |
| 必需 Pass 的输出缺失 | 使用定义允许且语义等价的替代路径，或停止依赖该输出的执行范围。无法隔离时拒绝本次执行，禁止发布未初始化的颜色、深度、拾取或历史结果。 |
| 图已冻结后输入失效 | 按既有访问契约重新验证。需改变依赖或访问范围时重新准备，不能在录制时偷换资源。已接纳部分按提交契约排空。 |

降级决定属于上层。GPU Core 不推断业务替代物。普通更新可继续，后台编译是否会占用宿主线程仍须按实际后端测量。若底层创建调用不可分割且成本较高，评估预热、推迟接纳或后端允许的异步路径。每帧限制调用次数不能保证单次耗时。

### 两个 View 消费同一场景

共享场景快照、兼容的不可变绑定、几何和等价的创建请求。每个 View 按自己的相机、目标、裁剪条件、历史和实际设备限制生成绘制结果。只有能证明输入及输出有效范围等价时才复用准备结果。不同相机或目标可能需要分别绘制。不得以合并次数作为正确性目标。

例如，游戏窗口已就绪，调试窗口的目标采样数不同且对应 Pipeline 仍在创建。游戏窗口继续绘制，调试窗口按上表处理，无需重新提取 World。调试窗口关闭时只撤回其需求。若已取得呈现图像，按[呈现契约](../gpu/frame-presentation.md)结束使用。独立 View 不因无关失败停顿，共用关键输入失败时按真实依赖传播。

只有有效输出才可被后续 View 使用为历史。跳帧或失败不自动推进历史。恢复时检查相机、尺寸、投影、管线、设备代和时间连续性。不兼容则重置，旧历史按实际 GPU 使用退休。Present 报错本身不足以判定所有离屏历史无效。

## 142–146 使用侧契约

在 `pipeline_definition` 按依赖顺序登记工厂，调用 `instantiate(device)` 为每个 View
创建独立的 `pipeline`。工厂按值持有配置，每次构造独立的 Feature 状态，由析构完成关闭。
定义后续变化不影响既有实例。控制线程串行使用，回调不得重入或保存本次借用。
`build(device, frame)` 为本次执行创建独立的 Blackboard 和 Graph，成功返回冻结计划。
计划中录制数据需自行保活，允许定义、实例及视图先释放。

各 Feature 先以只读输入 prepare，返回 ready、pending、unavailable 或 missing_input。
可选项未就绪时记录序号及原因，必需项未就绪则拒绝本视图。只有 ready 进入 build。
通过 `key<T>` 副本共享单赋值的逻辑结果。同类型不同键隔离，读者仍要声明真实图访问。
一旦开始修改图，失败即废弃本次构建。可选生产者跳过时必需读者仍须检查输入。

每次构建指定单调递增的帧序号、相机和投影身份、目标形状及格式。历史只在连续帧复用。
切镜或不兼容时释放旧历史，跳帧无需构建。宿主以本次成功计划及其实际写入提交调用
`publish_history`，保证传入的是该提交完整写入的单层单级颜色纹理。
实例检查设备、提交成功、描述和最新构建身份，失败不接管纹理。首版只保留一份已完成结果，
未完成时不等待。控制线程释放所有者，已接纳的命令按 GPU 规则保活。
进入下一轮特性准备时就会撤销上一轮的历史发布资格，即便新一轮构建最终失败。
这与帧序号不同，只有构建成功才消耗序号。需要复用历史时应在下一次准备前完成发布。

## 151 独立无光照输出

在设备线程用 `unlit_request::begin(device, material, library, vertex, entry, format)`
异步准备标准材质与无顶点流的三角列表。宿主推进实例，`try_take(device)` 成功返回
可共享的 `unlit`。定义以 `recipe.add(requirement::required, [pass](const auto&) { return pass; })`
登记，后续特性通过 `pass.output()` 取键并声明对颜色版本的读取或保留。
每次构建创建帧尺寸的单层颜色目标。无需 Scene、光源或 PBR。
格式或设备不匹配在准备阶段报告，用户片元与默认入口共用同一条路径。
本配置使用三个程序化顶点。网格顶点输入与深度附件见不透明路径。

## 152 不透明颜色与深度

`opaque_request::begin(device, items, format)` 从有序的标准材质和程序化顶点入口
准备整批绘制，`try_take(device)` 成功后得到可独立组合的 `forward_opaque`。
`color()` 和 `depth()` 分别提供两个输出键。录制时清一次颜色和深度，
随后保留两个附件，逐项应用 less 比较和深度写入。准备失败不发布部分结果。
管线和绑定由冻结图保活。程序化顶点与[场景网格](#场景网格绘制)共用该路径。

## 153–156 米制世界与直接光照

标准渲染统一 **1 世界单位 = 1 米**。宿主在场景提取时统一换算位置、模型尺寸、包围体、
LOD 距离、相机裁剪距离、光源范围与阴影距离。方向和法线无量纲。自定义 Slang 使用相同约定。
采用右手坐标，视图朝负 Z，普通投影近面深度为 0，远面为 1。

调用 `forward_lighting::pack(eye, lights)` 创建拥有型视图常量。颜色为非负线性 sRGB 乘数，
白色 (1,1,1) 保持给定强度。方向表示光的传播方向，打包时归一化。方向光用垂直入射照度
lux，点光和聚光用轴向光强 candela。局部光距离以米计，照度按距离平方反比衰减，
最近计算距离 1 厘米。光源中心方向未定义，返回零贡献。范围缺省时无限，显式范围必须为正，
乘以 max(0, 1 − (距离 / 范围)⁴)。聚光内外半角为弧度，满足 0 ≤ 内角 < 外角 ≤ π/2，
余弦空间线性插值后平方。参考 [KHR_lights_punctual](https://github.com/KhronosGroup/glTF/blob/main/extensions/2.0/Khronos/KHR_lights_punctual/README.md)。

首个 Forward 配置容纳 16 盏灯。容量仅适用于本技术，超限和非法值返回错误。
第 0 组第 0 项沿用标准材质，第 1 项为 65 个 float4。首行是相机位置与数量。
随后每灯四行依次为位置与类型、方向与范围（0 表示无限）、颜色与强度、内外角余弦和两项保留零。
类型 0、1、2 分别为方向光、点光、聚光。

调用 `opaque_request::begin_lit` 选择独立片元制品和视图常量，复用已发布材质的参数区。
每次请求复制输入并异步准备，使用同一批次的绘制共享一份视图上传。改变视图不修改材质版本。
片元入口调用 `granit_direct_pbr(world_position, world_normal)` 返回线性颜色，
采用 GGX、相关 Smith 可见性和 Schlick Fresnel，非金属正入射反射率取 0.04。
粗糙度下限 0.045。遮蔽参数留给间接光，直接光不乘环境遮蔽。自发光只加一次。
参考 [Filament 材质模型](https://google.github.io/filament/Filament.html)。

使用示例可参照[计算点光照的入口](../../../tests/shader_tools/lit.slang)，包含
[直接光照函数](../../../include/granit/standard/slang/pbr.slangh)后传入表面的世界位置与法线。
[光源声明](../../../include/granit/standard/slang/lighting.slangh)与材质声明可分别复用。
片元制品须保留三个标准材质成员和第二个 Uniform 的 rows 数组反射。

```cpp
namespace rd = granit::rendering;
rd::light lights[] = {
    rd::directional_light{{0, -1, 0}, 5000},
    rd::point_light{{0, 2, 0}, 120, 8},
};
auto view_lights = rd::forward_lighting::pack({0, 1, 3}, lights);
if (view_lights.failed()) return report(view_lights.error());
auto request = rd::opaque_request::begin_lit(device, items, format, view_lights.value(),
                                              library, "lit");
```

宿主在设备线程推进实例并观察 `try_take`。成功后将结果作为普通不透明特性登记。
视图位置、光源、材质或目标改变时重新准备，不能将旧视图的常量当作新视图使用。

## 场景网格绘制

`opaque_request::begin_scene` 接受按视图提取和排序后的 draw_list、同一视图的光照、
Caors 视图投影矩阵和制品库。默认入口使用 mesh 和 forward 两份制品的 main。
标准网格在位置 0、1 提供 float3 局部位置和法线。位置 8–15 为实例输入，
分别使用四列世界矩阵和四列世界到裁剪变换与世界矩阵的乘积。顶点输出位置 0、1
为插值的世界位置与世界法线，片元计算前归一化法线。世界矩阵须为仿射变换。

连续且几何、图元范围、材质相同的包自动分批。按每个实例 128 字节和显式预算准备上传。
请求接管所需引用，允许列表和原视图先释放。几何为图外只读输入，编码后由命令保活。
使用自定义入口时维持同一属性和跨阶段接口，未用的输入可省略。

## 阴影视图与缓存

GRP30、31、49 继承 RND51 的方向光级联阴影、聚光阴影与 PCF 过滤。图集按需引入。
点光源照明不要求同时提供点光源阴影。以下为目标契约。

- 对同一份场景快照，按各级光源视锥分别提取投影物。相机的 `draw_list` 可能缺少画面外
  的投影物，不能作为阴影的唯一输入。各视图独立记录所需 LOD，绘制采用实际驻留版本。
- 每个缓存结果只对生成它的设备代、光源投影与覆盖范围、分辨率、深度约定和投影管线有效。
  投影物集合、变换、驻留几何内容或影响遮挡的材质变化时重新生成。仅比较场景序号无法
  区分不同场景。无法证明等价时按失效处理。
- 只有成功写入的结果可以发布。失效后在途命令继续保活旧资源，迟到结果不能替代新版本。
  过滤时限制每次采样的有效范围，不能读取相邻级联或其他光源的区域。

### 标准阴影入口

标准路径由 Granit 自动管理，宿主提供场景快照、相机、光源与质量参数。自定义 Feature
可以独立替换标准路径，不要求普通应用生成光源矩阵、选择投影物或维护缓存。

`shadow_plan::directional` 根据 `shadow_camera`、方向光和 `shadow_settings` 生成
从近到远的光源视图。相机给出世界位置、前向、上向、宽高比、近远面和透视垂直视场角
或正交全高。距离单位为米。每级按相机前向深度选择，透视采用对数和均匀距离的中点，
正交均分。使用包围球固定投影宽度并按纹素对齐中心，预留过滤边缘。光源方向上的近端
向场景投影物扩展，LOD 距离仍以观察者为基准。
参考[级联阴影的分段与投影拟合](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/cascaded-shadow-maps)。

`shadow_plan::spot` 按光源位置、方向、外锥角和范围生成单个透视视图。阴影距离
限制最远接收位置。外半角达到直角时无法用单次有限透视投影覆盖，明确拒绝。
结果按层持有只读场景版本，用完后释放。无投影物时仍须产生有效的无遮挡结果。

`shadow_cache` 由每个视图按投影光源独占。设备线程调用 `begin` 提交计划和同一份着色器库，
随后通过 `poll` 非阻塞取得已准备的 `shadow_maps` 特性。将它登记在接收特性之前。
缓存只准备贴图、视图及绘制依赖。未命中时每级向主图登记一个写入 Pass，命中时直接导入。
黑板传递同一组逻辑版本，接收 Pass 逐级声明读取。没有接收者时允许裁剪阴影绘制。
仅实际执行且提交成功完成的写入可命中。构建、录制、拒绝、裁剪都不能发布结果。
主动失效隔离旧版本，不撤销已接纳的工作。原地修改几何内容时须失效并重新准备。
排队上传时，Forward 先为全部阴影层预留第三代 RGBA8 纹理的逻辑字节，容纳不下则不预留。
剩余预算均分给天空、场景和每层阴影的第三个缓冲槽。具体见[缓存预算](../../reference/standard.md)。
仅在提交完成、旧快照释放且设备确认资源空闲后重用阴影纹理，否则继续分配。
标准接收入口 `opaque_request::begin_shadowed_scene` 指定打包光源下标，仅衰减该光源直接光。
每次标准绘制绑定一组方向光级联或一张聚光图。使用独立纹理防止级联间串色。
独立缓存及兼容路径使用 Depth32 测试，颜色附件 RGB 保存 24 位深度，透明清屏代表无遮挡。
Forward 协调器在设备和归档支持时只写 Depth32，保留透明裁剪。图内以深度版本表达读写依赖，
缓存换格式时隔离旧纹理和场景布局。同设备的比较采样器由阴影快照共享。
接收端使用 3×3 等权核。核完全在图内时，原生路径每轴对前两点取线性平均、末点取中心，
四次比较采样按 4、2、2、1 加权后除以 9。边缘退回逐点比较，图外样本视为无遮挡。
`shadow_settings::depth_bias` 以归一化投影深度为单位，范围 [0, 1)，默认 0.0005。
提高偏移可减少曲面自遮挡条纹，过大会使接触阴影脱离物体。

### 159–161 环境光与天空

宿主提供已经解码的线性 sRGB HDR 立方体。工具侧调用 `environment_asset::bake`，
保存 `bytes()`。运行时 `load` 校验并复制制品，`environment_request` 在设备线程异步上传一次。
`environment_light` 引用已就绪的环境资源，指定照度、艺术倍率和绕世界 +Y 轴的旋转角。
`environment_light::sampling` 默认使用 `environment_sampling::prefiltered`。
显式选择 `environment_sampling::ambient_cube` 时，物体的间接光使用漫反射层六个面中心
的线性颜色，按旋转后的法线与反射向量分别以分量平方加权。镜面仍使用 BRDF 查找表，
但会丢失预过滤层中的方向细节。天空继续使用原图，均匀环境仍走常量采样路径。
`opaque_request::begin_environment_scene` 使用直接光与 IBL，可同时接收阴影。
`begin_sky` 独立生成天空，`forward_opaque::with_sky` 将天空作为不写深度的背景组合到同一图。

照度基准是各朝向平面的平均照度，等于全方向平均亮度乘 π。离线按每个纹素的立体角
和线性 Rec.709 亮度计算归一化因子。运行时指定目标 lux，倍率默认 1。均匀灰环境在
任意法线上产生目标照度。旋转保持全局基准，局部照度随方向改变。未标定的输入只提供
相对分布，目标值由宿主指定。天空、漫反射和反射共享同一旋转和缩放。曝光不烘入制品。

立方体按 +X、−X、+Y、−Y、+Z、−Z 排列，图像原点左上。首版采用独立于宿主容器的
二进制负载。天空复用零粗糙度级，粗糙度线性映射至 GGX 预过滤级。漫反射存储照度除以 π，
BRDF 两通道表按 N·V 和粗糙度索引。参考[漫反射积分](https://learnopengl.com/PBR/IBL/Diffuse-irradiance)
与[镜面分项积分](https://learnopengl.com/PBR/IBL/Specular-IBL)。离线卷积和运行时采样使用相同面朝向。

制品以 `GIB`、版本字节 1、两个小端 16 位数（面边长和每点样本数）开头。面边长
N 为 2–1024 的二次幂，样本数为 16–4096。RGBA8 图集宽 max(6N, 32)，高
2N + min(N, 16) + 32。每级的六个面水平排列，边长 S 的预过滤级起始行为
2(N−S)，漫反射从 2N 行开始，末尾左侧为 32×32 的 BRDF 表。环境颜色按共享指数编码，
线性值为 RGB 归一化值乘 2 的 (A 字节−128) 次方。BRDF 表使用线性 RG。
组 0 的绑定 7、8、9 分别为六行 float4、图集和线性采样器。更新运行库时须同步重建标准着色器归档。
首行依次为边长、有效照度、旋转余弦与正弦，第二行首项的绝对值为最大级号，负值表示线性图集。
天空使用末四行的逆视图投影矩阵。零到一正向深度。
对于面边长不超过 256 的非均匀环境，若设备支持 RGBA16Float 上传、采样和线性过滤，且所有非零颜色分量
乘 255 后均在正规半精度范围内，上传时展开共享指数，面内使用硬件过滤，采样后除以 255。
过滤权重的硬件精度可能导致像素有小幅差异。其他情况保留 RGBE 图集和手动过滤。
面边长大于 2 的线性图集需要天空和 IBL 归档支持 `granit_linear_edge`，旧归档需重新生成。
使用线性图集且只有一盏方向光时，标准 IBL 片元管线可用 `granit_sun_small_ibl` 特化常量
固定光源循环次数为一次，保留阴影、粗糙度插值和方向采样。六方向近似、其他光照组合及
缺少该常量的归档继续使用通用路径。
先解码到线性空间，再做面内双线性和相邻粗糙度级插值。距边界半个纹素内混合邻面，
角点处三面等权。末级每面只有一个纹素，按方向分量的绝对值归一化加权。
图集须满足设备纹理和单批上传限制。

### 162 标准材质透明绘制

`material_instance::set_alpha_mode` 选择 opaque、mask 或 blend，随下一次发布冻结。
默认 opaque。mask 对标准材质常量的透明度和裁剪阈值做比较，低于阈值的图元在相机和
投影物提取时同时排除。blend 不投射阴影。标准网格入口先绘制通过裁剪的实心物体，
再按包围体中心的投影深度从远到近稳定绘制半透明物体，深度相同保留传入顺序。
使用正向深度，透明绘制保留深度测试并关闭写入。相交图元不保证逐像素排序。
透明片元提供直通颜色与独立透明度，颜色附件按 source-over 累积预乘结果。
自定义标准网格入口使用相同约定，blend 变体的制品名为原名加 `_blend`。

材质发布和场景交付是两个时点。切换模式时，调用方用新快照重新收集绘制包，交给
`opaque_request::begin_scene` 准备。在 `try_take` 成功前保留上一次可用的
`forward_opaque`，继续用它录制。请求失败时可修复后重新准备。成功后整体替换，
避免把新绑定放进旧的排序和管线。见[切换验收](../../records/slang.md#标准场景透明模式切换)。

### 163 线性 HDR 目标

设备纹理、渲染图与标准前向入口接受 `texture_format::rgba16_float` 作为离屏颜色格式。
RGB 使用线性 sRGB 原色，允许超过 1，Alpha 仍表示覆盖率。每个分量为 IEEE binary16，
上传和回读按 RGBA 顺序，每纹素 8 字节，回读移除行尾填充。窗口格式独立选择。
浮点目标不可用时通过设备请求或管线准备报告失败，不静默截断到 UNORM。

### 164–165 手动曝光与离屏输出

手动曝光、filmic 色调映射和输出转换各自独立。宿主按视图配置曝光。

```cpp
namespace rd = granit::rendering;
rd::manual_exposure exposure{.ev100 = 12.f, .compensation_ev = 1.f};
auto scale = exposure.linear_scale(); // caors::result<float>，供自定义 Feature 使用
auto pending = rd::post_request::begin(device, library, rd::post_effect::tone_map,
                                       gpu::texture_format::rgba8_unorm);
// 设备线程轮询 try_take(device)，就绪后按视图组合。
auto feature = mapper.apply(forward.color(), exposure);
```

EV100 增加一档，进入色调映射的 RGB 减半，补偿增加一档则翻倍。
采用 [Filament 的相机曝光基准](https://github.com/google/filament/blob/main/filament/src/Exposure.cpp)，
倍率为 `exp2(compensation_ev - ev100) / 1.2`。拒绝非有限输入及不能表示为有限正值的结果。
曝光不作用于 Alpha，不改变光源、环境制品或原始 HDR 回读。

在帧格式为 RGBA16Float 的前向特性之后添加映射特性，通过输出键取得独立的线性颜色版本。
无天空时清为透明黑，有天空时背景不透明。输入为线性预乘颜色，对正覆盖率像素先还原
直通 RGB，曝光并映射后再预乘，零覆盖率返回透明黑。显示编码由输出转换负责。
例如覆盖率 0.5、直通红色 4 的像素，单位曝光下应得到红色 `0.5 * filmic(4)` 和 Alpha 0.5。
需要与背景共同参与光照映射时，在线性 HDR 内先合成再映射。
首版逐通道使用有理曲线 `x(x+0.1)/(x(x+0.6)+0.15)`，限制到非负输入，亮部趋近 1。

### 166 可选抗锯齿与输出编码

每个 `post_request` 仅准备一种效果。用同一接口单独请求 `post_effect::fxaa` 或
`post_effect::encode_srgb`，就绪后调用 `filter.apply(previous.color())`，分别添加至管线。
只有 tone_map 接受并要求曝光参数。推荐顺序为线性 HDR、色调映射、FXAA、显示编码。
需要线性合成时保留 FXAA 的预乘输出，目标已负责 sRGB 编码时省略最后一步。

FXAA 参考 [NVIDIA 的局部对比、边缘搜索和亚像素处理](https://developer.download.nvidia.com/assets/gamedev/files/sdk/11/FXAA_WhitePaper.pdf)。
首版最多向边缘两侧各搜索八个纹素，亮度或覆盖率中对比更强的信号决定边缘，
按同一权重过滤预乘 RGB 与 Alpha。输出编码还原直通颜色后应用 sRGB 分段函数，再预乘。
宿主负责选择效果次序，图版本本身不携带颜色空间标记。

### 167 Canvas 逻辑视口

Canvas 可独立绘制至透明背景，也可在线性色调映射后叠加到颜色版本，显示编码统一放在最后。
宿主按绘制顺序批量提交矩形和带 UV、颜色的索引三角形，只有相邻且纹理、采样与裁剪一致的
批次允许合并。字形已经完成整形和基线定位。Canvas 不持有窗口、控件树或输入状态。

每次提交显式描述逻辑视口，左上原点，
Y 轴向下。视口与目标同尺寸时一单位对应一个像素。由宿主选择缩放策略，库不查询系统 DPI。

```cpp
// 视口覆盖整张输出，物理尺寸来自 frame。
rd::canvas_viewport viewport{.origin = {0, 0}, .extent = {800, 600}};
rd::canvas_list list;
auto added = list.fill_rect({16, 12, 100, 24}, {1, 1, 1, 0.5f});
auto pending = rd::canvas_request::begin(device, library, format, viewport, list);
// 设备线程轮询 try_take(device)。就绪后直接添加 layer 或添加 layer.over(previous.color())。
```

顶点、字形位置与裁剪矩形使用同一映射，逐轴计算
`(position - origin) * target_size / extent`。例如 1600×1200 目标上，矩形从
(32, 24) 开始，占 200×48 像素。非整数比例保留顶点小数，裁剪向外取整并限制到目标内。
位图分辨率仍由字体提供方决定。适配器传入原始坐标与逻辑视口，避免重复缩放。

适配器使用原始顶点与裁剪坐标，视口由 DisplayPos 和 DisplaySize 给出。
验收覆盖非零视口原点、1 倍、1.25 倍、2 倍、空裁剪、跨目标复用以及独立运行。

`canvas_list::append` 复制一批顶点和局部索引，验证后重定位；相邻同状态范围合并。
颜色和可选纹理均为线性直通 RGBA，覆盖率在 [0,1]。纹理视图与采样器必须成对提供，
只接受图外已发布资源，调用方保活至请求就绪。输入列表在 begin 返回后可重用。
每个图层有独立颜色键，`over` 派生新键，输入与输出使用同一附件的相邻版本。
独立空列表产生透明黑，空叠加保留原图。设备线程异步准备和上传，图录制不等待。

### 168 Text 与不可变字形

宿主提交已排版的字形和
单通道覆盖率，Granit 管理设备图集、上传和 Canvas 批次。

```cpp
// 宿主以每逻辑单位 2 个位图像素栅格化，bearing 与宽高均使用位图像素。
rd::glyph_key key{font_key, glyph_id};
rd::glyph_bitmap bitmap{key, width, height, bearing_x, bearing_y, row_bytes, coverage};
auto upload = atlas.upload(device, std::span{&bitmap, 1});
// 设备线程轮询上传请求，成功发布后才可引用新增字形。
rd::positioned_glyph glyph{key, {32, 48}, {1, 1, 1, 1}, 2.f};
auto added = atlas.append_to(list, std::span{&glyph, 1}, clip);
```

- `font_key` 非零，包含字号、字体和栅格化参数。允许字形编号 0。上传返回前复制数据，
  行距为零表示紧密排列。宽高均为零的空白字形只登记键。
- 基线和裁剪均为 Canvas 逻辑坐标。每个字形显式给出正且有限的位图密度，默认 1。
  左上角为基线加 `(bearing_x, -bearing_y) / density`，逻辑尺寸为位图尺寸除以密度。
  更换目标尺寸只改变几何映射，不重新栅格化。
- 页面按需分配，页数有上限。已发布位置不移动，超出预算报告失败。缺字返回首个缺失键，
  整批不追加。保持跨页顺序，只合并相邻同状态绘制。调用方保活图集至 Canvas 请求就绪。
- 同键只接受相同的尺寸、bearing 和逐行有效覆盖率，忽略行尾填充。改变内容须换用新
  `font_key`，旧图层继续显示原字形。图集不隐式驱逐，释放旧版本可整体替换图集。
- `text_atlas::create(device, desc)` 创建设备专属图集，默认每页 512×512，最多 8 页。
  每个图集至多一个未消费的上传请求，轮询 `try_take(device)` 至成功后整批可见。
  失败或放弃请求不发布新键。既有字形可在上传期间继续使用。
- GPU 页使用白色 RGB 和覆盖率 Alpha，复用 Canvas 纹理管线。每页比单通道纹理多用
  三倍显存，避免依赖后端分量映射。字形四周保留一像素透明边界，采样使用线性过滤。
- 验收覆盖半透明覆盖率、负 bearing、双倍密度、跨页往返、空白与缺字、预算耗尽、
  上传失败和更新前后复用旧图层的输出。

### 169 Debug Draw 与逐帧列表

世界图元生成
临时无光照几何，屏幕图元追加到 Canvas。宿主拥有列表，按帧清空，持久图元由宿主重发。
同一列表需外部同步，不同列表可以并行构建。图元不持有设备、相机或场景对象。

```cpp
rd::debug_list debug{4096}; // 当前列表最多接受 4096 个图元
rd::debug_point a{{10, 10}, {1, 0, 0, 1}}, b{{80, 10}, {1, 0, 0, 1}};
rd::screen_primitive commands[] = {rd::screen_line{a, b, 2}};
auto submitted = debug.append(commands);
auto screen = debug.append_screen_to(canvas, clip);
debug.clear(); // Canvas 已复制几何
```

- 一条线段或一个实心三角形计一个图元。输入按批复制。无效坐标、颜色、线宽或容量不足
  均返回失败，整个批次不追加，不丢弃此前已接纳的命令。清空保留容量。
- 屏幕位置和线宽使用 Canvas 逻辑单位，左上为原点，Y 向下。线段扩展为平头矩形，
  零长度线段不产出几何。三角形支持逐顶点线性直通颜色。转换不消耗列表。

#### 世界空间调试绘制

世界命令按视图独立裁剪和展开，宽度使用目标像素。默认测试场景深度，
不写深度。可显式选择始终可见。相同空间内保持追加顺序。

```cpp
rd::world_primitive bounds[] = {rd::world_line{start, end, 2, rd::debug_visibility::depth_test}};
auto submitted = debug.append(bounds);
// 固定视图投影与物理目标尺寸，准备完成后可清空列表。
auto request = rd::debug_request::begin(device, library, debug, view_projection, extent, format);
// 轮询得到 layer 后，在配方中显式连接颜色和深度。
auto pass = layer.over(mapped.color(), scene.depth());
```

标准配方在线性色调映射后、Canvas 和显示编码之前叠加。颜色不受曝光影响，玻璃等透明混合材质
不写深度，玻璃后的辅助线依然清晰。实体及通过遮罩测试的表面可以遮挡辅助线。
颜色和深度均按保留内容的相邻版本传递，管线只比较深度，不写深度。后续使用
`pass.color()` 和 `pass.depth()`。两种可见性可以交错，只有相邻同模式图元合批。

`begin` 返回前已复制并投影图元。线段先在齐次空间裁剪，再沿屏幕法线扩展，
三角形由 GPU 裁剪。预算按展开后的顶点字节计。视图、投影或尺寸变化须重新准备。

### 170 单点对象拾取

接口面向宿主请求选中场景对象，不接管窗口事件。
调用方先把输入换算为该视图的物理像素。原点在左上，右边界与下边界不包含在内。
视图内容、几何、LOD 和矩阵来自同一次绘制提取。Canvas、调试图元及天空不参与拾取。

```cpp
rd::pick_point point{pixel_x, pixel_y};
auto pending = rd::pick_request::begin(device, library, draws, view_projection, extent, point);
// 由宿主正常推进设备。设备线程在可安全访问场景时分帧轮询，不等待 GPU。
auto result = pending.value().try_take(device, scene);
if (result && result->ok()) {
  std::optional<rd::object_id> hit = result->value(); // 空表示背景
}
```

- 请求绑定一个视图的一次点击，保留必要绘制依赖与本次编号表。采用独立图执行和回读，
  避免占用主图的唯一下载槽。将选中像素投影到 1×1 目标，只读回四个字节。
  不向调用方暴露可误配的原始下载或可跨帧复用的图元编号。
- ID 0 表示背景，其他值只索引本次请求的对象表。同一对象的不同图元返回同一
  [场景身份](render-scene.md)。成功回读后通过 `scene::contains` 校验所属场景和代次。
  跨场景、基线更换、删除和复用旧槽产生失效结果。回读失败或编号越界不得解释为背景。
  对象只发生位姿更新且身份仍有效时，点击指向请求当时的对象。悬停可由宿主丢弃过时请求。
- 不透明与通过遮罩测试的表面遵循主绘制可见性。跳过透明混合材质，点击玻璃选中后方实体。只处理标准静态网格位置，
  无法重现自定义顶点变形。调用方保证借用的网格内容在请求完成前不被改写。
- 验收覆盖视口边界、背景、近远遮挡、遮罩、透明表面、同一对象多个图元、双视图交错、
  旧结果晚到、场景替换、回读失败与请求提前释放。

## 172 标准 Forward PBR 配方

[无窗口示例](../../../examples/headless/forward_rendering.cpp)使用标准入口。
`forward_renderer` 共享配置，`forward_input::scene_view` 只借用到 `begin` 返回。
每个视图独占 `forward_view_state`，宿主推进实例并用 `try_take(device)` 取得配方。
更换设备、渲染器或原地修改几何内容前调用 `invalidate()`。见[多视图接入](../../guides/async.md#添加第二个视图)。

创建选项 `forward_options::opaque_depth_step` 以世界单位指定视深分段宽度，省略或传零保留提交顺序。
负值或非有限值返回 `invalid_parameter`。正值使纯不透明主视图按批次首对象中心的视深由近到远绘制，
同段保持原序，不拆实例批次。含透明物的视图和阴影沿用原顺序。依赖共面等深覆盖顺序时应关闭此项。

需要自行准备各项特性时，按 GRP07–10、22–23、30、34–37，宿主在设备线程推进场景、阴影与后处理请求。
准备完成后把同一视图的结果交给 [forward_recipe](../../../include/granit/standard/forward/forward.h)。
场景通过 `opaque_request` 准备，可包含直接光照、IBL 和透明队列，天空用 `with_sky` 合成。
配方自动登记该场景引用的阴影特性，使用原有黑板键和图访问声明。无需重复登记阴影。

```cpp
// 省略错误处理。scene 为已准备的 RGBA16F 场景，filmic 为 tone_map 过滤器。
auto recipe = rd::forward_recipe::compose(scene, filmic, rd::manual_exposure{2, 2}).value();
recipe.definition.add(rd::requirement::required,
                      [key = recipe.color](const auto&) { return download{key}; });
auto instance = recipe.definition.instantiate(device).value();
auto built = instance.build(device, frame).value();
```

`download` 是宿主提供的输出特性。帧格式为 RGBA16F，`hdr`、`depth` 分别指向
场景的线性 HDR 和深度。`color` 默认指向色调映射后的线性颜色。第四个参数可传
按顺序执行的过滤器序列，显式 sRGB 编码只能出现于末尾。若要叠加 Canvas 或调试图层，
先保留线性颜色，追加图层后再连接编码或直接交给执行硬件编码的输出端。
配方冻结本次场景、曝光和过滤器，资源由各特性保活。输入变化时重新组合。
实例按视图独立创建。构建阶段验证设备和帧兼容性，录制不等待资源。

组合失败不消耗输入。场景格式或编码顺序错误返回 `material_issue::incompatible`，
曝光无效或过滤器用途错误返回 `invalid_parameter`，修正后重新组合。
若 `build` 返回 `required_feature`，按 `index` 和 `reason` 定位未就绪的特性。
修正帧描述后可以用原序号重试，跨设备则须在目标设备重新准备特性。
