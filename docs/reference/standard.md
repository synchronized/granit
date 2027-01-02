<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 标准前向、阴影与拾取

链接 `granit::standard`，C++ 类型沿用 `granit::rendering`。
从[无窗口前向示例](../../examples/headless/forward_rendering.cpp)查看准备和提交顺序。
通用相机和场景快照见[视图契约](rendering.md#相机与视图)。

## 无设备预检

仅做布局检查时使用 `find_package(GranitMaterialLayout CONFIG REQUIRED)`，
链接 `granit::material_layout`。该包与运行库、Shader Tools 共用同一份布局契约。
起点见[独立消费者](../../tests/packaging/layout/main.cpp)。

### 标准表面

包含 [surface_layout.h](../../include/granit/standard/material/surface_layout.h)。
`standard_surface_layout::description()` 提供族、GUID、字段名、默认值和透明度参数。
描述借用静态存储。对每个目标分别解析实际片元反射，成功的布局独立持有映射。

```cpp
namespace rd = granit::rendering;
using surface = rd::standard_surface_layout;
auto layout = surface::resolve(format, entry);
if (!layout) return report(layout.error());
auto field = layout.value().field(surface::base_color);
rd::surface_values values{.metallic = 0.2f, .roughness = 0.5f};
auto bytes = layout.value().pack(values.edits());
```

- `resolve` 接受组 0 的独立常量入口或组 1 的标准贴图材质。绑定 0 的纯色块为 48 字节，
  贴图块为 208 字节。拒绝错位、缺失或错误类型。贴图入口的视图组由 Forward 检查。
  反射缺少类型时返回 `missing_type`。通用布局解析允许按名称重排，不能替代标准校验。
- 从 [Shader Tools](shader-tools.md#离线读取阶段) 的归档视图传入 `fragment->reflection`。
  直接消费编译结果时调用 `shader_tools::resolve_standard_surface(format, interface)`，
  有 `paired_layout` 时优先使用配对接口。跨目标复用字节前检查 `compare(other).bytes`。
- `matches_block(entry, group, mapped)` 仅检查绑定 0。贴图须传 `true`，纯色默认 `false`。
  默认组为 0。标准 Forward 光照片元用组 0 共享灯光、阴影与环境，用组 1
  复用材质快照的绑定组。独立无光照入口仍用组 0。升级时重新生成标准归档与嵌入头，
  旧单组光照片元会在准备时被拒绝。
  运行时仍包含 `surface.h`，使用相同的 GUID 和 `standard_surface::apply`。
  编辑、设备准备和发布见[材质发布](rendering.md#材质发布)。

### 标准贴图材质

按几何输入调用 `standard_surface::create(library, inputs)`。无需 GPU 设备。
Forward 根据已发布的材质模板选择光照、阴影、环境与混合变体，同一视图可混用四种模板。

| 用途 | forward_inputs | standard_surface_layout 描述 | 额外顶点输入 |
|---|---|---|---|
| 纯色 | `basic` | `description()` | 无 |
| 仅基色贴图 | `textured` | `textured_description()` | UV0 |
| 无法线的多贴图 | `mapped_no_normal` | `mapped_no_normal_description()` | UV0 |
| 完整 PBR 贴图 | `mapped` | `mapped_description()` | UV0 和切线 |

纯色使用 `mesh_unlit`。贴图模板依次查找直接光、阴影与 IBL 组合、IBL、阴影路径的同类
不透明程序。首个命中项必须通过布局校验，失败时保留错误。缺少同类程序时返回
`invalid_definition`，不自动降级材质。绘制时仍须提供实际光照路径的程序。
自定义程序或需指定程序身份时直接传 `shader_program`。
构建时见[按功能裁剪](../guides/build.md#按功能裁剪标准着色器)。

三种贴图模板共享常量块和 `base_color_map`、`base_color_sampler` 的 GUID。
仅基色模板只声明下表第一行。向它提交其他贴图会拒绝整次编辑，修订保持不变。
无切线的多贴图模板省略绑定 5、6，其余槽的 GUID 和绑定号保持不变。
每一对绑定依次为二维纹理和普通采样器，多个槽可共享资源。

| surface_maps 成员 | 组 1 绑定 | 采样与常量的组合 |
|---|---|---|
| base_color | 1、2 | 线性基色与覆盖率逐分量相乘 |
| metallic_roughness | 3、4 | B 乘金属度，G 乘粗糙度 |
| normal | 5、6 | RGB 解码为切线空间法线，XY 乘 normal_scale |
| occlusion | 7、8 | R 乘间接光遮蔽系数 |
| emission | 9、10 | 线性 RGB 乘自发光颜色 |

基色和自发光的 sRGB 输入使用 sRGB 格式，采样时硬件将 RGB 解码为线性值，
Alpha 保持线性。已在线性空间的颜色和其余数据贴图使用线性格式。
用 `standard_surface::select_inputs(maps)` 按已知贴图选择最小模板。渐进加载时改用
`surface_map_usage` 描述最终需求，避免每次上传都改变布局。例如基色、金属粗糙度与
遮蔽贴图可在没有切线的网格上使用同一模板。旧归档需要用新版工具重新生成才能选择此模板。

```cpp
#include <granit/integrations/caors/standard_async.h>
namespace rd = granit::rendering;

// 设备执行器上的协程中，每台设备创建一次并保留 resources。
auto resources = co_await rd::create_surface_defaults(device);
if (!resources)
  co_return;
rd::surface_map_usage usage{.base_color = true, .metallic_roughness = true, .occlusion = true};
auto inputs = rd::standard_surface::select_inputs(usage);
auto definition = rd::standard_surface::create(library, inputs);
if (!definition)
  co_return;
rd::material_instance instance(definition.value());
// 首次只有基色驻留。后续用同一个实例重新提交当前全部贴图。
rd::surface_maps maps{.base_color = rd::surface_map{color.ref(), sampler.ref()}};
if (!rd::standard_surface::apply(device, instance, values, maps))
  co_return;
auto pending = rd::standard_surface::prepare(device, instance, resources->refs());
if (!pending)
  co_return;
auto ready = co_await std::move(pending).value();
if (!ready || !instance.publish(device, std::move(ready).value()))
  co_return;
```

两个 1×1 线性纹理及采样器由返回对象持有。白色保持各乘法系数，平坦法线保持几何法线。
自发光贴图暂未驻留时，如果希望暂时关闭自发光，应同时将自发光系数设为零。
默认输入只填补省略项，不能替代失效的显式绑定。`apply` 的贴图参数是完整覆盖，
逐张加载时要同时提交之前已驻留的贴图，避免把它们清掉。

设备重建时先调用 `instance.detach_device()`。原发布快照由持有方保留至旧绘制结束，
旧准备结果不能再次发布。在新设备上重新创建默认资源，按 `pending_resources()` 恢复显式
纹理与采样器后重新准备和发布。白色、平坦法线和默认采样器不会进入待恢复列表。
等待 `create_surface_defaults(device)` 时保持设备对象存活且不移动，继续推进实例和执行器。

下例仅绑定基色和采样器，省略错误分支。

```cpp
namespace rd = granit::rendering;
using surface = rd::standard_surface;
auto definition = surface::create(library, rd::forward_inputs::textured);
rd::material_instance instance(definition.value());
rd::surface_maps maps{.base_color = rd::surface_map{color.ref(), sampler.ref()}};
auto edited = surface::apply(device, instance, values, maps);
auto candidate = instance.prepare(device);
// 在设备线程推进后轮询，保留 instance 和 candidate。
auto result = instance.try_publish(device, candidate.value());
```

`apply` 成功后实例保活选中的资源。传入新的纹理视图和采样器再准备、发布即可替换，
旧快照和在途绘制继续使用原资源。完整覆盖会清除省略的贴图，增量更新使用 `instance.edit`。

模板要求的纹理或采样器未绑定时，直接准备会失败。可调用
`surface::prepare(device, instance, {.white = white.ref(), .sampler = sampler.ref()})`
为基色提供白色和普通采样器。完整模板缺法线时还要提供 `flat_normal`，线性值为
(0.5, 0.5, 1)。缺省资源由调用方按设备共享并保活至发布，不进入持久覆盖或待恢复列表。
切换设备时先 `detach_device()`，在新设备上重新关联资源后再准备。
标准 Forward 按材质的 Alpha 模式自动设置片元特化常量 `granit_blend`。
普通与 `_blend` 程序仍可分别查找，二者共享片元代码。直接创建底层管线时，
用 `entry.specialize("granit_blend", 1)` 设置混合片元，并选择 `source_over`，
关闭深度写入。省略常量时默认值为 0，输出 Alpha 为 1。程序名不会自动修改管线状态。
自定义片元如声明同名常量，即采用上述约定。

标准混合路径使用采样后的覆盖率。要启用贴图遮罩，设置
`surface_values::alpha_cutoff`（默认 0.5），对实例调用
`set_alpha_mode(alpha_mode::mask)`，随后准备并发布快照。
纯色模板沿用常量裁剪。标准贴图模板要求 UV0，使用基础色因子 Alpha 乘以纹理 Alpha，
将乘积和阈值分别限制在 [0, 1]，仅丢弃低于阈值的片元。白色默认纹理的 Alpha 为 1。
sRGB 视图只对颜色解码。通过测试的片元写深度并输出不透明颜色。

Forward 为贴图遮罩设置 `granit_mask = 1`，保留 `granit_blend = 0`。
投影和拾取从同一材质组读取常量、基础色和采样器。孔洞既不投影也不遮挡后方的拾取。
不同视图的采样足迹可能不同。切换纹理应发布新快照，原地改写纹理内容须等待在途读取
结束并使阴影缓存失效。使用旧标准归档时请重新编译，缺少必要的特化或辅助程序会失败。

### 完整更新

离线只需 `granit::material_layout` 和 `<granit/standard/material/surface_layout.h>`。
按最终用途选模板，贴图暂未驻留时也保持该选择。运行时用 `surface.h` 提交同一份选项。

```cpp
rd::surface_options options{};
options.alpha = rd::alpha_mode::mask;
options.sidedness = rd::surface_sidedness::double_sided;
options.uv.base_color.set = rd::surface_uv_set::uv1;
rd::surface_map_usage usage{.base_color = true};
auto inputs = rd::standard_surface_layout::select_inputs(usage);
auto issue = rd::check_forward_layout(vertex_layout, inputs, usage, options);
if (issue == rd::forward_layout_issue::none) {
  auto updated = rd::standard_surface::apply_full(device, instance, values, maps, options);
  // 成功后仍需准备和发布快照。
}
```

- 四参数预检要求输入与最终用途选出的最小模板一致。运行时根据实例模板验证坐标，
  不根据当前驻留数量推断用途。未提供的槽清除覆盖，准备时由中性资源补齐。
- 纯色使用 `standard_surface::apply_full(instance, values, options)`，要求默认坐标，无需设备。
  完整更新会替换 Alpha 和面向，传入默认选项会恢复不透明和原光栅状态。
- 修改在实例控制线程执行，涉及设备时须在设备线程执行。实际变化只增加一次修订并撤回候选，
  失败或重复相同覆盖保留候选。首次显式覆盖默认值也算修改。已发布快照仍独立保活。
- 只补图时可继续用 `apply(device, instance, values, maps)` 保留坐标、Alpha 与面向。
  传入完整的驻留集合，遗漏的槽会清除。

### 逐槽纹理坐标

离线使用最终贴图用途选择模板。运行时传入同一份坐标配置，贴图可以稍后驻留。

```cpp
rd::surface_uvs uv{};
uv.base_color = {.set = rd::surface_uv_set::uv1, .offset = {0.25f, 0.f},
                 .scale = {2.f, 1.f}, .rotation = 0.5f};
auto inputs = rd::standard_surface_layout::select_inputs({.base_color = true});
auto issue = rd::check_forward_layout(vertex_layout, inputs, uv);
if (issue == rd::forward_layout_issue::none) {
  auto edits = rd::standard_surface_layout::mapped_edits(inputs, values, uv);
  // 成功后用 layout.pack(edits.value()) 离线打包。
}
```

- `surface_uvs` 的五个槽与 `surface_maps` 同名，默认 UV0 和单位变换。先缩放，再绕原点
  旋转（弧度），最后平移。UV1 使用位置 4 的 `float2`，仍须提供 UV0。未选择 UV1
  时可只提供 UV0。遮罩投影和拾取只检查并使用基色槽的坐标。
- 预检拒绝非有限数值、未知坐标集和模板未声明槽的非默认配置。法线槽的切线基来自
  UV0，只支持正缩放与平移，其他变换返回 `unsupported_normal_uv`。
- `standard_surface::apply(device, instance, values, maps, uv)` 一次更新所有坐标、
  常量与贴图。失败保留原修订。省略最后一个参数时保留已有坐标，显式传 `{}` 可重置。
  每个带资源的材质快照保留上传常量供绘制检查，生命周期随快照结束。
- 三种贴图模板在原三个向量后按上表顺序各追加两行 `float4`，前三项为仿射矩阵，
  首行第四项选 UV0 或 UV1，次行第四项保留为零。需重新生成归档并重编消费者。
  旧 48 字节贴图块会被拒绝，纯色块保持不变。

### 透明混合与排序

将实例设为 `alpha_mode::blend` 并重新发布。标准场景先绘制不透明和遮罩材质，
再按对象世界包围体中心的投影深度 `z/w` 从远到近稳定排序混合包，深度相同保留
绘制列表顺序。中心在相机后方或 `w` 为零时排序深度按零处理。程序化
`begin_lit` 没有包围体，调用方负责顺序。

混合材质执行深度测试但不写入深度，使用 `source_over` 合成。
贴图材质的源 Alpha 为基础色因子 Alpha 与纹素 Alpha 的乘积，限制在 [0, 1]。
混合包不参与标准投影和拾取。相交物体和单个网格内的三角形没有逐像素排序保证。

裁剪 Shader 库时保留所选光照路径的基础入口以及各实际输入对应的程序。
仅贴图材质使用混合时无需额外保留纯色混合程序。缺少实际使用的混合入口会导致
场景准备失败。切换模式时可继续使用上一次成功准备的场景，直到新请求成功。

### 单面和双面材质

标准场景使用逆时针正面。设置实例后按常规准备并发布快照，面向可与遮罩或混合组合。

```cpp
namespace rd = granit::rendering;
auto changed = instance.set_sidedness(rd::surface_sidedness::double_sided);
```

| `surface_sidedness` | 剔除 | 背面光照 |
| --- | --- | --- |
| `unchanged`（默认） | 无 | 保留已有法线 |
| `single_sided` | 背面 | 背面不参与绘制 |
| `double_sided` | 无 | 在法线贴图计算后翻转世界空间着色法线，直接光和环境光共用 |

改变模式增加一次修订并撤回待发布候选。重复设置同值或传入非法枚举不改变修订。
已发布的 `material::sidedness()` 保留原值。标准场景、投影和拾取按世界变换
左上 3×3 行列式的负号调整绕序，显式模式下不同绕序的相邻实例分批。
镜像按世界矩阵判断，调用方应保持投影和顶点绕序约定一致。退化变换不保证有效法线。

标准光照片元通过 `granit_double_sided` 特化启用背面光照。自定义光照片元在
显式双面模式下必须支持该常量。程序化 `begin_lit` 没有世界矩阵，按输入绕序处理。
基础 `begin` 和自定义绘制管线由调用方决定光栅和着色策略。

### Forward 几何

包含 [layout.h](../../include/granit/standard/forward/layout.h)。
上传前可用纯值布局检查标准场景路径。位置 0 为位置，位置 1 为法线，均为 `float3`。
贴图模板使用 `check_forward_layout(layout, inputs)`，要求位置 2 为 `float2` UV0。
缺失或格式错误分别返回 `missing_uv`、`invalid_uv`。
`forward_inputs::mapped` 还要求位置 3 为 `float4` 切线，w 分量表示手性。
无 UV 的网格使用 `forward_inputs::basic` 和纯色模板。白色缺省贴图不会放宽顶点要求。

```cpp
namespace gpu = granit::gpu;
namespace rd = granit::rendering;
gpu::vertex_stream_layout streams[] = {{24}};
gpu::vertex_attribute fields[] = {{0, 0, 0, gpu::vertex_format::float3},
                                  {1, 0, 12, gpu::vertex_format::float3}};
auto issue = rd::check_forward_layout(gpu::vertex_layout{streams, fields});
```

`forward_layout_issue::none` 表示布局通过。最多 7 条逐顶点流，基础模板的位置 2–7 可放额外属性，
位置 8–15 供实例数据使用。步长须为 4 的倍数且不超过 2048 字节，属性偏移按 4 字节对齐。
重复位置、空闲流、越界属性或实例流会失败。预检不读取顶点值，也不校验自定义着色器。

链接 `granit::standard` 并包含 `opaque.h` 后可直接调用 `check_forward_layout(geo)`。
该调用不保活资源。设备归属、缓冲区用途、容量及索引范围见[几何与绘制](rendering.md#几何与绘制)。

### 预烘焙顶点动画

固定拓扑的远景模型可以共享一个动画几何版本。宿主负责烘焙、播放时间、各级驻留和
覆盖动画的世界包围体。使用 [geometry_upload.h](../../include/granit/rendering/geometry_upload.h)
中的 `animated_vertex`，每帧按源几何的最终顶点顺序填写模型空间绝对位置、法线和
切线。索引重排或去重后须同步更新帧表。手动创建索引时仍由宿主保证索引值合法。

```cpp
auto upload = rd::vertex_animation_request::begin(device, far_source_mesh, 64, vertices);
```

传入 `mesh` 时，`mesh_animation_request` 交付可直接驻留的网格。所有图元必须来自同一
`geometry` 或其 `select_attributes` 视图。独立创建的几何即使顶点数相同也会被拒绝。
图元顺序、范围、材质槽和各自的属性子集保留，全网格只上传一次帧表。
传入单个 `geometry` 时仍交付几何。两种入口都允许蒙皮源，自动移除关节索引与权重，
至少要保留一个其他属性。原网格仍可用于骨骼动画。

设备线程调用，立即复制输入。源必须有效且未绑定顶点动画。元素数量为非零
帧数乘顶点数。方向须非零，切线与法线不平行，手性为 ±1 且同一顶点各帧一致。
没有法线贴图时可以将整个片段的切线留为全零。每帧每顶点占 48 字节 GPU 存储，
受缓冲区和单次只读存储绑定上限约束。超限时宿主可拆分片段并重复边界帧。

在原设备上用 `try_take(device)` 等待成功，或用 `try_take_queued(device)` 在提交接纳后
取得 `gpu::queued<mesh>` 或 `gpu::queued<geometry>`。提前交付仅限同一默认队列，帧退休时检查
连续成功。两个入口共享一次交付，返回空表示仍需推进。对应协程入口是
`caors_as_task` 与 `caors_as_queued_task`。放弃请求不会撤回已接纳的提交。

以下示例假定已经取得上传结果 `far_mesh`，材质和包围体已设置。

```cpp
actor.levels = {{0.f, near_mesh}, {140.f, far_mesh}};
actor.pose = near_pose;
actor.animation = rd::vertex_sample{63, 0, .25f};
```

`geometry::animation_frames()` 返回帧数，属性子集保留版本。快照校验全部驻留级：
骨骼图元仍需有效姿态，顶点动画图元需要同一组合法帧号和有限的 [0,1] 权重，
包括端点处未参与插值的帧号。纯顶点动画对象可省略 `pose`。只更新采样值不会重新
上传帧表或拆分兼容批次。各通道使用实际驻留级的几何，位置线性插值，法线和切线
重新正交化，方向退化时采用较近端点。切换片段时从未绑定顶点动画的源几何或网格派生新版本。

裁剪标准库时按需加入 `vertex-animation`，例如
`--features forward-renderer,base-color,pbr,picking,skinning,vertex-animation`。
缺少所需程序或法线贴图需要的切线时准备失败。升级后同步重编使用者和着色器归档。

### GPU 蒙皮

使用 [geometry_upload.h](../../include/granit/rendering/geometry_upload.h) 的
`geometry_upload_desc::skin` 给每个顶点提供一个 `skin_vertex`。四个关节索引均须在
0–255 内，零权重的槽也要引用有效关节。四个权重须有限、非负，总和与 1 的差不超过
0.0001。上传会复制数据并追加一条流，占用位置 5、6，各为一个 `float4`。
留空时沿用原有静态布局。已上传的关节流在几何寿命内须保持不变。

使用 [skin.h](../../include/granit/rendering/skin.h) 的
`palette_request::begin(device, matrices)` 传入 1–256 个对象空间的最终仿射变换。
请求立即复制矩阵，在设备线程调用 `try_take(device)` 或通过
[geometry_async.h](../../include/granit/integrations/caors/geometry_async.h) 等待。
将成功结果赋给 `object::pose`。世界变换由 `object::world` 给出。
宿主负责逆绑定、坐标空间转换和变形后的世界包围体。

场景检查所有驻留图元的 `geometry::required_joints()`，拒绝矩阵不足的对象。
收集绘制时检查设备归属。快照和绘制列表共享只读版本，旧版本可跨帧完成。
连续图元共享姿态绑定且其他绘制条件兼容时可合批。即使绑定相同，姿态版本变化仍使
投影缓存失效。判断版本是否相同须比较 `joint_palette`，不能只比较 `group()`。

多个对象可把矩阵视图组成非空数组，调用 `palette_batch_request::begin`。例如

```cpp
using namespace granit::rendering;
palette_matrices poses[]{first_matrices, second_matrices};
auto request = palette_batch_request::begin(device, poses);
```

输入只借用到 `begin` 返回。用原设备的 `try_take` 或 Caors 协程等待，按输入顺序
一次取得 `caors::vector<joint_palette>`。错误设备不消费请求，失败不交付部分结果。
销毁或取消请求后，宿主仍需推进已接纳的工作。每批使用一份布局和一个只读存储缓冲，
批内共用一个绑定组。矩阵连续存储，一次上传，每关节 48 字节。两个 41 关节姿态共
3,936 字节。标准绘制自动传递逐实例采样参数。

**预烘焙动画。** 将关键帧按姿态批量上传一次，保留返回的版本数组。宿主根据播放进度
选择两个帧下标和权重。下面的 `frames` 为已上传的同批版本，`a`、`b` 为有效下标。

```cpp
auto sample = frames[a].interpolate(frames[b], t);
if (sample.ok())
  actor.pose = sample.value();
```

`interpolate` 仅构造不可变版本，不分配或提交 GPU 资源。可在任意线程读取有效版本。
两个输入须非空、同批、等长且未经插值。权重须有限且在 [0, 1] 内，违反约束返回
`invalid_argument`。权重为 0 或 1 时分别返回起点或终点。相同版本插值仍返回原版本。
可跨非相邻帧或从末帧回到首帧。宿主须保证骨架顺序和网格版本兼容。
跨批过渡可在分段处重复边界帧。顶点着色器对最终仿射矩阵逐分量线性插值后蒙皮，
大角度旋转可能收缩或退化，可提高烘焙采样密度。需要刚性旋转时由宿主求解后上传动态姿态。

自定义绘制须从每个包的 `pose.first_joint()` 和 `pose.target_joint()` 取得相对绑定起点的
矩阵下标，各加上顶点的局部关节编号，按 `pose.weight()` 混合。单姿态两下标相同，
权重为零。保留旧快照的采样参数即可独立回放。

整批字节数须同时满足 `max_buffer_size` 和 `max_storage_binding_size`，关节总数须可用
32 位无符号整数表示。超出时返回 `unsupported`，宿主可拆成多批。
保留任一版本会保活该批缓冲区和布局，建议按更新频率和寿命分批。跨帧更新新建批次。

**同队列提前取用。** 默认的 `try_take`、单姿态请求及协程等待上传完成。
单姿态、批量姿态、几何和[纹理](gpu.md)上传请求都支持 `try_take_queued(device)`。
成功返回 `gpu::queued<T>`，其中 `value` 是可供同一默认队列后续提交使用的资源，
`upload` 单独观察最终上传。批量姿态按输入顺序交付。设备执行器上的 Caors 任务可用
`co_await caors_as_queued_task(owner, std::move(request))` 等到接纳。姿态与几何使用
`<granit/integrations/caors/geometry_async.h>`，纹理使用 `texture_async.h`。
直接等待请求或调用 `try_take` 仍等待上传完成。
两种取用方式共享一次交付。容量不足时保留命令，继续推进后重试。拒绝或接纳状态不明时不交付。

```cpp
// 每次宿主推进后调用。只有成功分支才能安装本批姿态。
if (auto ready = request.try_take_queued(device)) {
  if (ready->ok()) {
    auto& batch = ready->value();
    actor.pose = batch.value.front();
    // 如需单独追踪上传错误，保留 batch.upload 的副本。
  } else {
    // 处理 ready->error()，不要安装新姿态。
  }
}
```

帧退休协程可用 [`co_await queue.wait_until(draw.point())`](gpu.md#协程等待)。
手动推进时检查 `device.default_queue().reached(draw.point())`，其中 `draw` 是后续绘制的
提交观察者。返回假时继续推进，成功为真才可确认此前上传和绘制连续成功。返回错误时丢弃
相关姿态和依赖它的帧结果，按设备状态处理失败并推进排空。该检查也包含更早的无关提交。
只查绘制自身的 `status()` 不能排除前序上传失败。若没有后续绘制，可检查
`batch.upload.status()`。释放观察者不会撤销已接纳工作。设备丢失后仍须等待安全退休。
不要在提交绘制之前同步等待上传终态，否则无法重叠。

使用 Forward 时，在 `forward_renderer::begin` 前设置
`input.uploads = gpu::upload_policy::queued`。视图轮询与协程共用该选择，自动处理场景常量、
实例缓冲、天空和各阴影层。仍须等绑定、视图和管线可用。准备结果可能没有上传或包含多次
上传，直接返回原绘制对象，统一检查帧的绘制点。默认策略为 `completed`。

独立绘制、阴影缓存、Debug、Canvas 和拾取的 `begin` 或 `begin_*` 在必需参数后接受
可省略的配置结构。默认等待上传完成，创建后策略固定。只需提前消费时可单独指定
`.uploads`，其他字段沿用默认值。

```cpp
auto request = opaque_request::begin_scene(
    device, list, format, lights, vp, library, {.uploads = gpu::upload_policy::queued});
```

`scene_options` 默认使用 `mesh` 和 `forward`，可通过 `.vertex`、`.fragment` 覆盖。
`.instance_budget` 限制实例字节数。环境光场景可指定 `.shadows` 和 `.light_index`。
Debug 和 Canvas 用 `.budget` 指定字节预算。指定多个字段时遵循 C++20 的声明顺序。
拾取仍等待读回并检查绘制点。Canvas 在上传成功前不复用该缓存页。

持续更新时，可在设备线程保留 `palette_cache`，向单姿态或批量请求的 `begin` 传入
第三个实参 `&cache`。缓存最多保留三页，每页含缓冲、布局和绑定组。仅在同设备、关节
总数相同、旧姿态和使用该绑定组的命令均已释放时复用，否则直接申请新页。每次仍完整上传
本批矩阵。提前交付的页须等上传成功后才允许复用。销毁缓存不会撤销请求或已发布的姿态。
自定义绘制须持有姿态至命令录制完成，不能在释放版本后继续使用借用的绑定组。

原有单姿态入口也按实际关节数上传。升级时重新生成含 `skinning` 的着色器归档和嵌入头，
旧归档可能无法识别批内偏移或双帧插值编码。新布局省略仿射矩阵的固定末行，
三个 FP32 四维向量分别保存线性变换的三列，各自的 w 分量依次保存平移的 x、y、z。

静态图元无需姿态绑定。标准前向颜色与深度、投影和拾取在顶点着色器中共用四影响
线性混合，拾取将该流映射到位置 9、10，保留对象编号和像素变换。

裁剪标准着色器库时，在原有功能上追加 `skinning`，例如
`--features forward-renderer,base-color,pbr,picking,skinning`。缺少所需程序时准备失败。

## 前向准备

- [forward_renderer](../../include/granit/standard/forward/forward.h) 与
  `forward_view_state` 属于 `granit::rendering`，链接 `granit::standard`。
  `forward_input.scene_view` 借用到 `begin` 返回。前向路径从同一次观察取得视点、
  投影和逆矩阵，使用完整快照选取阴影投射物。
  共享配置可复制，视图状态只移动。状态绑定首次启动的配置，换配置前先失效。
  重复启动返回 `not_ready`，空闲取值返回 `stale`。错误设备不能消费本轮结果。
  准备阶段可上传数据，最终图提交与呈现由调用方负责。

在设备线程串行使用 `forward_view_state`。`begin` 成功后保留状态，
`try_take(device)` 返回空时继续推进实例，终态只能取一次。

同一视图可跨帧复用连续实例的分批范围。每帧仍按当前可见对象、几何范围、材质绑定、
姿态绑定和绕序检查批次，重新写入变换与姿态采样参数。混合透明物体按当前视角排序后分批。
阴影层独立裁剪，只有对象顺序与驻留级一致且主视图没有混合透明包时才共享分批结果。

同一视图的场景、天空和每个阴影层各有两个常规上传槽。旧配方、图或命令仍在使用时
不覆盖存储。槽位都忙时另行申请，不等待旧帧。用量小于原容量一半或用途改变时重新分配。

排队上传时，`forward_input::extra_cache_bytes` 限制该视图额外保留的第三代存储，
默认 16 MiB，设为零禁用。三级 1024 阴影优先占用 12 MiB，余下 4 MiB 均分给五个缓冲槽。
独立阴影缓存通过 `shadow_cache_options::extra_cache_bytes` 限制第三代纹理，默认同上。
预算按逻辑字节计算，不含常规槽、在途资源、临时分配及驱动开销。调低预算不会撤销旧快照。
场景常量和实例流无法合并时，独立实例流仍按需申请。天空可复用绑定组，场景组继续绑定
本帧阴影视图。一次准备内匹配的批次可共用管线请求，绘制顺序不变。

| 情况 | 调用方动作 |
|---|---|
| `begin` 返回 `not_ready` | 上一轮尚未结束，继续取值或显式放弃 |
| `begin` 返回 `incompatible` | 检查是否换了共享配置。切换前调用 `invalidate()` |
| `try_take` 返回 `device_mismatch` | 回到原设备取值，或放弃原状态 |
| `try_take` 返回 `stale` | 当前没有待取结果，下一轮从 `begin` 开始 |

更换设备、渲染器或原地修改几何内容前调用 `invalidate()`。它放弃当前视图的等待与缓存，
已接纳的工作仍须推进。多视图的交替推进见[异步指南](../guides/async.md#添加第二个视图)。

## 从自定义 Shader 复用计算

包含 [effects.slangh](../../include/granit/standard/slang/effects.slangh) 即可使用下列函数。
该头不声明入口、常量缓冲、纹理或采样器。由调用方提供绑定、坐标系与数据。

```cpp
#include "granit/standard/slang/effects.slangh"
GranitBrdf material = granit_brdf(base, metallic, roughness);
float3 direct = granit_direct_light(material, normal, view, light, incident);
float3 indirect = granit_indirect_light(material, irradiance, filtered, ab, occlusion);
```

颜色使用线性空间。法线、指向观察者和指向光源的向量须已归一化。
直接光包含入射余弦，发光项由上层另加。间接光由调用方提供漫反射辐照度、
按粗糙度预过滤的镜面值与 BRDF 查找表系数。可自行选择 Cube 或二维图集。
对预乘颜色单独调用 `granit_filmic(color, exposure)` 时传线性曝光倍数，
最后需要显式编码才调用 `granit_encode_srgb`，避免与附件自动转换重复。

## 阴影与输出

方向光按相机前向深度划分 `shadow_settings::cascade_count` 级，
`distance` 限制最远接收深度。每级沿光线传播方向剔除完全落在接收区下游的投影物，
保留与边界相交或可能从上游投影到接收区的物体。因此逆光时，超出阴影距离的角色
仍可能参与近景投影。自定义 `shadow_camera` 应覆盖需要接收阴影的视野。

[shadow_cache](../../include/granit/standard/shadow/shadow.h) 按投影光源和视图独占，
在设备线程调用。`begin` 替换在途等待，成功值为真表示命中已完成的缓存。
`poll` 取得 `shadow_maps` 后，贴图按需由主图写入。原地修改几何内容前使缓存失效。
使用 `forward_recipe::compose` 时，配方自动登记场景引用的阴影特性。

内容变化时仍须重新绘制。同一设备、分辨率和层数下，缓存每层常规保留上一代的
一张 RGBA8 贴图（1024×1024 时每层逻辑大小为 4 MiB）。只有最后一次写入已连续成功，
旧 `shadow_maps`、导入图和设备依赖均已释放，才会复用存储并创建新视图。
仍被占用时直接申请新贴图，受设备预算约束。`invalidate()` 同时放弃备用贴图，
已交付的快照与在途命令仍按各自的生命周期保活资源。

自定义接收端持有同一份 `shadow_maps`，在生产特性之后调用 `outputs(board)`，
为空时报告缺失输入。对选用的级联调用 `graph.read(pass, versions[i])`。
`sample(i)` 提供只借用的视图、视图投影矩阵、距离轴、区间、分辨率和偏移。
图版本只在当前建图有效，跨帧复用贴图也要重新取得版本。设备重建后须重新准备。
按齐次世界坐标与距离轴的点积选层。投影除以 w 后，深度范围为零到一，
Y 轴由上至下映射到纹理。视锥外按可见处理。

独立 `shadow_cache` 用深度附件选取最近面，RGBA8 保存 24 位深度和空白标记。
将读取的颜色、接收深度和偏移传给 `granit_shadow_visibility` 得到单点可见性。
标准滤波对九个点求平均。不能将此颜色图直接绑定到比较采样器。

只需同尺寸窗口输出时，在 `begin` 前设置 `input.window = encode`，其中 `encode` 是
与窗口格式匹配的 `encode_srgb` 滤镜。返回的 `recipe.definition` 已含最终窗口输出，
直接实例化并用取得的图像提交，勿重复追加 `to_surface`。帧输入仍为 RGBA16F。
设置窗口表示允许省略中间颜色和半精度量化，因此与离屏路径可能存在舍入差异。

纯不透明、预过滤环境、原生深度阴影、标准 Filmic 映射至 RGBA8、新版归档且目标为
RGBA8/BGRA8 UNORM 时可直接写入窗口。`recipe.direct_surface()` 返回真时不生成
`hdr` 与 `color`，仍提供深度。条件不足时自动追加普通窗口输出。需要附加滤镜、
叠加、缩放或读回时不要设置 `window`，照常组合中间颜色和最终编码。

准备成功后读取 `recipe.paths()`，按值取得本次配方的实际选择。示例：

```cpp
auto paths = recipe.paths();
bool cube = paths.cube_ibl == forward_path::enabled;
bool prepass = paths.depth_prepass == forward_path::enabled;
bool needs_hdr = paths.direct_surface == forward_path::non_opaque;
```

`disabled` 表示没有请求。其余未启用值指出首个原因，例如 `binding_limit` 表示绑定数不足，
`depth_shadows_unavailable` 表示缺少原生深度阴影路径，`missing_program` 表示归档缺少所需程序
或特化。另可检查 `depth_shadows` 和 `depth_sort`，后者为 `already_ordered` 时没有重排批次。
这些值记录准备时的选择，不表示绘制已提交或呈现。

直出时可用 `recipe.direct_readback()` 生成独立的离屏回读定义，仍按 RGBA16F 帧格式构建。
使用原绘制、阴影和窗口像素格式，回读字节按该格式排列。它会重新执行绘制，适合抽样验证，
不读取交换链或系统合成结果。非直出配方返回 `incompatible`。

创建 `forward_renderer` 时可传入 `forward_options`。正的 `opaque_depth_step` 按批次首对象
中心视深分段稳定排序，不拆分实例。含混合物体时保持既有排序。`depth_prepass` 仅在
全部材质不透明且归档提供深度阶段时，用正偏移预写保守深度。颜色阶段仍严格比较并写回真实深度，
相同绘制顺序下共面片元仍由先绘制者覆盖。两项默认关闭，依赖共面覆盖顺序时请关闭排序。
预处理增加顶点工作量，建议按场景测量。

`environment_request(device, asset, {.cube_ibl = true})` 为可线性过滤的非均匀图集
额外上传预过滤镜面和辐照度立方体。原图集继续供天空、BRDF 查找与兼容路径使用。
128 像素面宽时额外纹素约 1.01 MiB，未计分配对齐。仅新版纯深度阴影程序在无混合、
完整预过滤模式下使用硬件跨层过滤。立方体接缝和最粗层的过滤权重可能与图集不同。

`forward_renderer` 内部优先直接保存和采样 Depth32。需要设备支持深度比较、
当前尺寸的深度附件与采样组合，以及包含对应 `depth_cast`、`depth_ibl` 系列程序的新归档。
旧归档、缺少对应程序或设备能力不足时，自动沿用 RGBA8 路径。资源创建和提交失败仍按原契约报告。
两条路径都使用 3×3 等权核，边界外按可见处理。原生深度没有 24 位编码量化，
偏移临界处可能有像素差异。该选择不改变独立阴影缓存及 `shadow_sample` 的格式。

未选择窗口直出时，配方的 `hdr` 和 `depth` 分别指向场景的线性 HDR 和深度，`color` 是后处理输出。
叠加界面时先保留线性颜色，将显式 sRGB 编码放到末尾。
见[后处理接口](../../include/granit/standard/post/post.h)与[查看器](../../examples/model_viewer/viewer.h)。

## 拾取结果

[pick_request::begin](../../include/granit/standard/picking/picking.h) 使用同一视图的绘制列表、
投影与输出尺寸。坐标以左上角为原点，单位为物理像素，右边界和下边界不包含在内。
请求保活几何和遮罩材质，宿主保持网格与纹理内容稳定至完成。设备线程在可安全读取场景时调用
`try_take(device, scene)`。

- 外层为空时尚未就绪。成功值为空表示命中背景，不必再次轮询。
- 成功值含 `object_id` 时可回查对象。`stale_object` 表示命中对象已失效。
- 重复消费返回 `consumed`。销毁请求放弃结果，在途工作仍须推进。

## 二维叠加与调试

- [Canvas](../../include/granit/standard/canvas/canvas.h) 的图外纹理视图与采样器成对借用至请求就绪。
  在设备线程给 `canvas_request::begin` 末尾传入 `{.cache = &cache}` 可跨请求复用资源。
  ImGui 渲染器自动使用此缓存。单图集请求按视图和采样器身份复用绑定，裁剪矩形仍逐批设置。
  构造 ImGui 渲染器时可用第三个参数 `{.uploads = gpu::upload_policy::queued}`，
  让 Canvas 几何上传获接纳后即可用于同一默认队列的绘制。宿主须在帧退休时用绘制提交点
  检查队列连续成功。默认等待上传完成，两种策略下图集都在上传成功后发布。
  缓存最多保留三份几何及其 CPU 副本。顶点和索引数量相同时分别比较内容，完全相同可共享。
  局部更新要求旧图层和引用它的渲染图均已释放，且上次绘制提交已完成，否则另选空闲页或新建。
  每次请求仍按完整几何检查预算。缓存副本共享存储，销毁或重置所有副本可释放缓存持有的引用。
- [Text](../../include/granit/standard/text/text.h) 的 `font_key` 由宿主提供且非零，
  同一字形键的内容不可变。基线使用 Canvas 逻辑坐标。
- [Debug Draw](../../include/granit/standard/debug/debug_draw.h) 的 `debug_list` 逐帧构建，
  由宿主同步。容量按图元数计，批量失败不修改已接纳内容。跨帧显示需重新提交。

[拾取与文字测试](../../tests/unit/gpu/mock/picking_text.inc)覆盖异步结果与资源寿命。
