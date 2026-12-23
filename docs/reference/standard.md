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

- `resolve` 要求片元只使用组 0、绑定 0 的 48 字节标准块，拒绝错位、缺失或错误类型。
  反射缺少类型时返回 `missing_type`。通用布局解析允许按名称重排，不能替代标准校验。
- 从 [Shader Tools](shader-tools.md#离线读取阶段) 的归档视图传入 `fragment->reflection`。
  直接消费编译结果时调用 `shader_tools::resolve_standard_surface(format, interface)`，
  有 `paired_layout` 时优先使用配对接口。跨目标复用字节前检查 `compare(other).bytes`。
- `matches_block(entry, group)` 仅检查指定组绑定 0 的标准块，允许旧反射缺少类型。
  默认组为 0。标准 Forward 光照片元用组 0 共享灯光、阴影与环境，用组 1
  复用材质快照的绑定组。独立无光照入口仍用组 0。升级时重新生成标准归档与嵌入头，
  旧单组光照片元会在准备时被拒绝。
  运行时仍包含 `surface.h`，使用相同的 GUID 和 `standard_surface::apply`。
  编辑、设备准备和发布见[材质发布](rendering.md#材质发布)。

### Forward 几何

包含 [layout.h](../../include/granit/standard/forward/layout.h)。
上传前可用纯值布局检查标准场景路径。位置 0 为位置，位置 1 为法线，均为 `float3`。

```cpp
namespace gpu = granit::gpu;
namespace rd = granit::rendering;
gpu::vertex_stream_layout streams[] = {{24}};
gpu::vertex_attribute fields[] = {{0, 0, 0, gpu::vertex_format::float3},
                                  {1, 0, 12, gpu::vertex_format::float3}};
auto issue = rd::check_forward_layout(gpu::vertex_layout{streams, fields});
```

`forward_layout_issue::none` 表示布局通过。最多 7 条逐顶点流，位置 2–7 可放额外属性，
位置 8–15 供实例数据使用。步长须为 4 的倍数且不超过 2048 字节，属性偏移按 4 字节对齐。
重复位置、空闲流、越界属性或实例流会失败。预检不读取顶点值，也不校验自定义着色器。

链接 `granit::standard` 并包含 `opaque.h` 后可直接调用 `check_forward_layout(geo)`。
该调用不保活资源。设备归属、缓冲区用途、容量及索引范围见[几何与绘制](rendering.md#几何与绘制)。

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

[shadow_cache](../../include/granit/standard/shadow/shadow.h) 按投影光源和视图独占，
在设备线程调用。`begin` 替换在途等待，成功值为真表示命中已完成的缓存。
`poll` 取得 `shadow_maps` 后，贴图按需由主图写入。原地修改几何内容前使缓存失效。
使用 `forward_recipe::compose` 时，配方自动登记场景引用的阴影特性。

自定义接收端持有同一份 `shadow_maps`，在生产特性之后调用 `outputs(board)`，
为空时报告缺失输入。对选用的级联调用 `graph.read(pass, versions[i])`。
`sample(i)` 提供只借用的视图、视图投影矩阵、距离轴、区间、分辨率和偏移。
图版本只在当前建图有效，跨帧复用贴图也要重新取得版本。设备重建后须重新准备。
按齐次世界坐标与距离轴的点积选层。投影除以 w 后，深度范围为零到一，
Y 轴由上至下映射到纹理。视锥外按可见处理。

标准路径继续用独立深度附件选取最近面，RGBA8 保存 24 位深度和空白标记。
将读取的颜色、接收深度和偏移传给 `granit_shadow_visibility` 得到单点可见性。
标准滤波对九个点求平均。原生比较采样适用于另建的深度纹理，不能直接绑定此颜色图。

配方的 `hdr` 和 `depth` 分别指向场景的线性 HDR 和深度，`color` 是后处理输出。
叠加界面时先保留线性颜色，将显式 sRGB 编码放到末尾。
见[后处理接口](../../include/granit/standard/post/post.h)与[查看器](../../examples/model_viewer/viewer.h)。

## 拾取结果

[pick_request::begin](../../include/granit/standard/picking/picking.h) 使用同一视图的绘制列表、
投影与输出尺寸。坐标以左上角为原点，单位为物理像素，右边界和下边界不包含在内。
请求保活几何，宿主保持网格内容稳定至完成。设备线程在可安全读取场景时调用
`try_take(device, scene)`。

- 外层为空时尚未就绪。成功值为空表示命中背景，不必再次轮询。
- 成功值含 `object_id` 时可回查对象。`stale_object` 表示命中对象已失效。
- 重复消费返回 `consumed`。销毁请求放弃结果，在途工作仍须推进。

## 二维叠加与调试

- [Canvas](../../include/granit/standard/canvas/canvas.h) 的图外纹理视图与采样器成对借用至请求就绪。
- [Text](../../include/granit/standard/text/text.h) 的 `font_key` 由宿主提供且非零，
  同一字形键的内容不可变。基线使用 Canvas 逻辑坐标。
- [Debug Draw](../../include/granit/standard/debug/debug_draw.h) 的 `debug_list` 逐帧构建，
  由宿主同步。容量按图元数计，批量失败不修改已接纳内容。跨帧显示需重新提交。

[拾取与文字测试](../../tests/unit/gpu/mock/picking_text.inc)覆盖异步结果与资源寿命。
