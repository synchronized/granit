<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 场景、视图与材质

链接 `granit::rendering`。本页的类型位于 `granit::rendering`。
[标准前向](standard.md)沿用这个命名空间，需另选 `standard` 组件。

## 单材质网格与静态场景

[几何](../../include/granit/rendering/geometry.h)创建成功后，调用 `mesh::create(device, geo)`
绘制完整范围。存在索引流时使用索引数，否则使用顶点数。唯一图元使用材质槽 0。
子范围、多图元或多槽网格仍传入图元列表和槽数。

[无窗口示例](../../examples/headless/forward_rendering.cpp)用 `standard_surface::apply(mat, values)`
一次覆盖基色、自发光、金属度、粗糙度、遮蔽、法线强度和透明裁剪阈值。
`surface_values` 省略项使用标准默认值。此操作按三个 GUID 调用批量编辑，保留透明模式，
只改部分参数时直接使用 `set` 或 `edit`。准备与发布仍由调用方推进。

只读场景可用 `snapshot::create(objects)` 复制对象并发布独立快照。每次创建都有独立的
对象身份域，起始同步点为 `{1, 0}`。快照共享几何和已发布的材质。需要增量更新、
跨帧回查身份或控制快照容量时使用下面的长期场景。

## 场景更新与快照

### 按对象身份反查代理

[object_id](../../include/granit/rendering/scene.h) 提供 `std::hash` 特化。
宿主可用 `caors::unordered_map<object_id, proxy_index>` 或标准库哈希容器。
按预计对象数 `reserve`，用 `replace` 和 `apply` 返回的身份维护映射。
遍历已成功消费快照的视图时，按该视图自己的快照取键。

```cpp
auto objects = view.source()->objects();
for (auto row : view.visible()) {
  auto it = proxies.find(objects[row.index].id);
  if (it != proxies.end())
    draw_proxy(it->second);
}
```

同一对象可以对应多个绘制包，按包反查时直接用包的 `id`。
映射不会保活对象。旧快照仍需访问原代理时，宿主应保留对应映射和代理至读者退出。
判断身份当前是否有效用 `scene::contains`。哈希值可能冲突，不能持久化或代替对象身份。

### 更新与发布

[scene](../../include/granit/rendering/scene.h) 在单一控制线程更新。
首次发布前先用 `replace` 安装基线，否则返回 `invalid_epoch`。
`apply` 要求同一 Epoch 且序号恰好加一。收到 `invalid_sequence` 时先核对是否漏批或重复应用。
场景的已应用进度 `applied()` 与已发布版本 `published_revision()` 可以不同。

| 操作 | 成功后 | 失败时 |
|---|---|---|
| `replace` | 安装更高 Epoch 的完整基线，废弃旧对象身份 | 继续使用原基线 |
| `apply` | 原子应用下一批创建、更新和移除，按创建顺序返回新身份 | 校验失败时修正同一批后重试 |
| `publish` | 取得只读 `snapshot`，副本共享存储 | 槽满返回 `capacity`，释放旧读者后只重试发布 |

视图仍引用旧快照时也会占用容量。用 `scene::stats()` 检查存活数量和上限。
`bytes` 和 `peak_bytes` 按在用快照的对象、LOD 和材质元素统计，不含空闲容量。
快照保留对象及渲染依赖，外部 GPU 缓冲区的字节仍可能改变。

最后一个读者释放快照时，场景可保留一份已清空的对象数组，最多 1 MiB。
仅当数组容量等于当前对象数时才复用。对象数变化或场景销毁时释放空闲数组。
空闲数组不占快照槽位，也不保留材质或几何资源。
[场景测试](../../tests/unit/rendering/scene_test.cpp)覆盖增量、快照和可见性。

## 相机与视图

相机描述从哪里看以及如何投影。通用 `view` 保存用这台相机、按指定输出尺寸观察一份
场景快照的结果。例如，同一场景同时绘制到宽屏主窗口和方形预览时，可以共用相机参数，
分别更新两个 `view`。预览的水平视野更窄，画面两侧的物体可能只出现在主窗口。
这两个结果都可以用于自定义绘制，无需创建前向渲染器。

链接 `granit::rendering`，包含 [view.h](../../include/granit/rendering/view.h)。
`view.consume(snapshot, camera, output)` 以 `gpu::pixel_extent` 推导宽高比。相机使用右手坐标，
深度范围为零到一。默认透视，设置 `orthographic_height` 后使用正交投影。
`horizontal_shift` 是光轴的 NDC 横坐标，正值向右。可选第四参数 `viewport` 仅支持全幅。
零尺寸、非全幅区域和无效投影返回 `invalid_view`，更新失败保留原结果。

- `view.objects()` 返回只读 `visibility`，可传给 `draw_list::collect` 和 `demand_source`。
  借用到下次成功更新或销毁。自定义视锥直接调用
  [visibility::consume](../../include/granit/rendering/scene.h)，无需相机或前向渲染器。
- `frame.scene_view` 可省略。提供时借用至构建返回，未更新或尺寸不符返回 `invalid_frame`。
  宿主负责保证准备和构建使用同一次观察，并维护帧的相机、投影身份和切镜标记。

## 几何与绘制

CPU 数据用 [geometry_upload_request](../../include/granit/rendering/geometry_upload.h)。
在设备线程调用 `begin(device, {vertex_count, streams, attributes, indices})`。
每条流从首顶点起算，支持交错或分流。可省略索引，或提供紧密排列的原生
`uint16`、`uint32` 索引。请求检查各流的实际读取范围及每个索引，复制输入后返回。
一次上传共用一个缓冲区，尾部补齐到四字节，补齐不计入索引数。大批数据需预留
CPU 副本、暂存和目标缓冲空间，宿主自行安排分批。

每次推进实例后调用 `try_take(device)`。外层为空时保留请求，下次继续。
接纳前容量不足会重试，提交完成后才能取走一次几何，随后调用
`mesh::create(device, geo)` 或指定图元范围和材质槽。传错设备不消费请求。
取消或销毁请求会放弃结果，已提交的资源等安全退休后释放。设备关闭或丢失时
放弃原请求，在新设备上重新上传。

[geometry_buffer](../../include/granit/rendering/geometry.h) 在设备线程接收唯一缓冲区所有权，
失败保留输入，成功后副本共享寿命。几何创建检查布局与容量，上传方保证索引值合法。

从已有几何裁剪属性时，调用 `full.select_attributes(device, filtered)`。从
`full.attributes()` 复制要保留的属性，沿用原流编号、偏移和格式。例如去掉位置 3
的切线，位置 4 的 UV1 保持不变。结果保留顶点数、索引和 `required_joints()`，
共享缓冲区，按原流顺序移除未使用的流并更新属性流编号，无需重新上传。
空集、重复或改写属性、跨设备和删除任一蒙皮属性（位置 5、6）都会失败。
`geometry::create` 只创建静态几何，不从缓冲区内容推断蒙皮语义。

[draw_list::collect](../../include/granit/rendering/draw.h) 在设备线程检查归属。
绘制列表不依赖原视图的寿命。重排后重新取得包与批次，不能继续使用原借用。

## 程序与材质

[程序库](gpu.md#选择着色器)按 Shader、Program、格式和选择字节精确匹配。
以下示例中 `fields` 是与片元反射匹配的参数声明，`selection` 来自宿主的 `selection_key`。

```cpp
auto program = library.find_program("material", "surface", selection);
if (!program) return report_missing_program();
auto layout = material_template::create(program, {.family = "surface", .parameters = fields});
if (layout.failed()) return report(layout.error());
material_instance instance(std::move(layout).value());
```

模板持有完整程序，入口取自反射。空程序、异端格式、计算或纯顶点程序均不能创建图形材质。
使用这个重载时，描述中的 `library`、`shader` 和 `entry` 留空。发布实例得到 `material` 后，
用 `draw_pipeline_request::begin(device, published, format)` 创建管线。可继续传入深度状态、
组布局、顶点布局和特化值。标准颜色材质可用 `standard_surface::create(program)`。

独立阶段库仍由 `material_template::create(desc)` 选片元，创建管线时显式传顶点库和入口。
两种调用方式不能混用。带程序目录的库缺少组合时不会按别名拼装。标准效果按
`standard` 下的 `顶点名_片元名` 查询对应程序。实际调用见[前向示例](../../examples/headless/forward_rendering.cpp)。

### 使用完整程序绘制程序化三角形

对由 `standard_surface::create(program)` 发布的材质，可直接使用程序里的顶点和片元。
下面两种请求都要求顶点入口按顶点编号生成位置，不需要顶点流或额外绑定。

```cpp
using namespace granit::rendering;
auto single = unlit_request::begin(device, published, format);
opaque_item items[] = {{.surface = published}};
auto opaque = opaque_request::begin(device, items, format);
```

基础不透明绘制允许同批包含两种材质。每项独立选取路径，完整程序项保留默认顶点字段，
独立阶段项提供顶点库、名称和入口。不能再给程序材质指定另一份顶点代码。
`begin_lit` 仍显式指定光照片元和顶点。需要几何顶点流的 `mesh_unlit` 不适用于上例。

## 离线材质布局

使用标准表面或标准前向路径时，先看[无设备预检](standard.md#无设备预检)。
下面的通用解析器适用于自定义布局。

只做 CPU 布局检查时使用 `find_package(GranitMaterialLayout CONFIG REQUIRED)`，
链接 `granit::material_layout` 并包含 [material_layout.h](../../include/granit/rendering/material_layout.h)。
仅宿主工具和仅运行库安装均包含此包。两者一起消费时必须使用匹配的布局库与 Caors。
[独立消费者](../../tests/packaging/layout/main.cpp)无需设备、窗口、Slang 或 GPU 后端。

- Cook 对每个目标调用 `shader_tools::resolve_material_layout(format, interface, desc)`。
  选用交付接口，存在 `paired_layout` 时优先使用它。由调用方指定各目标的成员名和槽号。
- 已有反射时调用 `rendering::material_layout::resolve(format, entry, desc)`。
  严格校验需要类型信息，缺失时返回 `missing_type`，请重建对应旧阶段。
  运行时可通过 `material_template::layout()` 取得同一布局。旧模板保留按字节检查的能力。
- `field(id)` 和 `resource(id)` 返回借用的物理字段或资源声明。布局持有名称、初值与映射。
  `pack(edits)` 对本次参数覆盖打包，空值使用默认值，未写入字节为零。
- `compare(next)` 分别判断同一组显式值能否迁移、相同逻辑值能否沿用字节、
  组和绑定能否沿用。变更初值后要重新计算未覆盖的参数。设备代和资源寿命另由运行时校验。

## 材质发布

`parameter_id` 是 `caors::guid`。自定义参数由调用方提供并保存非空 GUID，同族内唯一。
重命名和热重载沿用原 GUID，迁移同时检查类型。标准材质直接使用 `standard_surface`
提供的常量。名称查询用于定位参数，名称和槽位都不能替代持久身份。

单控制线程编辑 `material_instance`，涉及 GPU 的操作在设备线程串行执行。
数值批量编辑失败或无变化时保留修订和候选。持续选择的资源在编辑成功后可释放原所有者，
直接传给 `prepare` 的临时资源由宿主保活到发布或放弃。
再次绘制已发布材质时可直接保留快照，或通过 `current(device)` 取回。该方法只返回最近
一次成功发布的版本，编辑后可能落后于实例修订。若要求最新值，比较两者的 `revision()`，
并确认本次临时资源和默认输入与发布时一致。仅更换这些输入不会改变逻辑修订，仍需重新
准备和发布。重复调用 `prepare` 会申请新绑定，成功接纳新候选后旧候选失效。

资源清除列表可作为 `edit` 第四个参数。设备重建时使用 `detach_device()` 和
`pending_resources()`，详见[材质事务及重新关联](../design/rendering/material.md)。

- [material_template::create](../../include/granit/rendering/material.h) 接收
  `material_template_desc`。迁移长参数调用时按字段填写，`group` 和 `binding` 默认是 0。
  `find_parameter(name)` 按主模板的逻辑名称查找数值或资源 ID，区分大小写。
  未找到返回 `invalid_parameter`。高频编辑复用 ID，保留 prepare/publish 的快照边界。
- [material_instance::try_publish](../../include/granit/rendering/material.h) 对 `prepare`
  返回的候选做一次非阻塞推进。返回空时保留候选，成功时发布并返回快照。
  错实例返回 `stale`，原实例仍可继续。错设备终止该候选。重复发布、实际编辑或
  新准备替换后的旧候选返回 `stale`。失败保留上一份已发布快照。
  [异步推进指南](../guides/async.md#在事件循环中推进异步操作)说明等待与关闭。

[材质测试](../../tests/unit/gpu/mock/rendering.inc)覆盖迟到候选、发布失败和设备预算。
选择标准前向路径时，先发布材质，再将版本纳入场景快照。

## 管线与历史

在产生纹理的特性之后、实例化之前，可用
`recipe.definition.add_texture_readback("readback", recipe.color)` 追加必需的回读。
它复制名称和键，后两个参数为 mip 和数组层，默认均为 0。自定义管线也可传入自己
发布的纹理版本键。通道名须唯一，纹理需有 `copy_src` 用途且选定子资源已写入。
缺少键时构建返回 `required_feature` 和 `missing_input`，回读声明失败返回 `build`，
两者都提供特性下标。每批只允许一次回读，结果从提交回执的 `download` 取得。

[pipeline_definition](../../include/granit/rendering/pipeline.h) 保存配置和工厂。
每次实例化产生独立状态。`pipeline` 绑定一个设备和一个视图，在控制线程串行使用。

- `build` 成功才消耗帧序号。失败丢弃本次图，特性自己的准备状态不会回滚。
  成功后检查 `built_frame.skipped`，将 `plan` 交给[渲染图执行](render-graph.md#执行与恢复)。
- 使用历史时保留 `built_frame` 至提交，发布历史时保留至发布结束。
  调用方保证对应提交完整写入纹理。`publish_history` 拒绝未完成或迟到的结果，
  失败时调用方仍持有传入纹理。
