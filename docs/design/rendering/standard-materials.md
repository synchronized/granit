<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# 标准材质的覆盖率、面向与纹理坐标

当前行为见[标准效果](../../reference/standard.md)。覆盖率、面向和坐标已随
[v0.93.0](../../versions/v0.93.0.md) 交付，统一更新见[v0.94.0 计划](../../versions/v0.94.0.md)。

## 调用方与兼容性

沿用 `granit::rendering`、三组常量 GUID、五个可选贴图槽和已有 `alpha_mode`。
现有[独立坐标重载](../../reference/standard.md#逐槽纹理坐标)的最后一个参数是
`surface_uvs`。若只按最后一个参数类型重载，`apply(device, instance, values, maps, {})`
将无法确定类型。候选方案用 `apply_full` 明确表达完整替换，保留现有局部更新语义。
下列片段为设计草案，尚不能直接编译。

```cpp
surface_options options{};
options.alpha = alpha_mode::mask;
options.sidedness = surface_sidedness::double_sided;
options.uv.base_color.set = surface_uv_set::uv1;
values.alpha_cutoff = 0.5f;
auto inputs = standard_surface_layout::select_inputs(usage);
auto issue = check_forward_layout(layout, inputs, usage, options);
if (issue == forward_layout_issue::none) {
  auto result = standard_surface::apply_full(device, instance, values, maps, options);
  // 检查 result 后再准备并发布新材质。
}
```

- 将两个枚举的唯一定义移至无设备的 `rendering/material_layout.h`，保留命名空间、枚举值
  和原头文件可见性。`surface_options` 放在 `standard/material/surface_layout.h`，
  默认使用 `opaque`、`unchanged` 和单位 UV 变换。纯色提供 `apply_full(instance, values, options)`。
- 选项和贴图用途是无设备值。离线与运行时共享布局预检，按模板声明的用途选择输入，
  不因纹理暂未驻留而改变布局。预检应拒绝用途和输入不一致、未知枚举及非有限变换。
- 复用实例的 Alpha 和面向状态。通用材质层只接收这两个状态及已有参数和资源编辑，
  由标准层把 UV 转成字段。先校验状态、暂存数值并取得资源依赖，再统一提交。
  只改状态也须经过提交点。更新值、资源和选项作为一次编辑，
  发生变化仅增加一次修订，失败保留旧值和候选。已有重载保留既有模式与选项，
  单独调用 `set_alpha_mode` 仍有效。默认新实例保持不透明、原光栅状态和 UV0。
- 保留纯色无 UV 路径。贴图槽缺省沿用中性资源，基础色白纹理 Alpha 为 1。
  无效引用和跨设备绑定报错。设备重建保留选项，重新关联资源后再发布；
  旧修订或旧设备候选不得覆盖新结果。在途命令继续保留旧绑定。
- 不改变通用自定义材质语义。调用方负责资产解析、贴图驻留、切线生成和持久化。

## 三条绘制路径

以 [glTF 2.0](https://github.com/KhronosGroup/glTF/blob/main/specification/2.0/Specification.adoc)
的遮罩阈值和双面光照语义为参考。复用 `surface_factors.w`，不另设阈值。

| 模式 | Forward | 投影与拾取 |
| --- | --- | --- |
| opaque | 忽略覆盖率，写深度 | 保留几何覆盖 |
| mask | 低于阈值丢弃，相等保留，保留处写深度 | 同一规则，孔洞不写深度或对象 ID |
| blend | 沿用 source_over，深度测试且不写深度 | 沿用排除策略 |

P1 基线中 `src/rendering/material.cpp` 由常量算出 `discarded()`，绘制前可跳过整包。
保留纯色快速路径。标准贴图遮罩须允许片元决定覆盖，不能仅凭常量提前剔除。
三条路径共用 Slang 函数，将基础色因子 Alpha 与采样 Alpha 相乘后限制到 [0, 1]，
和同范围阈值比较。Alpha 不作 sRGB 解码。各视图使用各自的导数选择 mip，
一致性指采样规则和阈值一致，不承诺跨投影相同像素。

遮罩投影和拾取只读取所需常量、基础色和采样器，复用材质快照，避免占用光照组。
缓存键覆盖实际布局、特化、绕序和剔除状态。资源或阈值变化须使旧投影内容失效，
仅换纹理无需重建相同布局的管线。缺少必要程序时显式失败，禁止退回实心轮廓。

面向区分沿用现状、显式单面和双面。单面剔除背面，双面关闭剔除并依据片元正反面
对最终着色法线翻转一次。镜像实例按行列式符号拆批并调整绕序，三条路径同步。
沿用 `src/standard/forward/opaque.cpp` 的混合包中心投影深度稳定降序，
验证合批不破坏同深度顺序。相交几何和单网格内三角形排序不在范围内。

## 坐标与布局

每槽独立保存 UV 集、缩放、弧度旋转和偏移，默认单位变换。按缩放、旋转、平移
依次执行，参考 [KHR_texture_transform](https://github.com/KhronosGroup/glTF/tree/main/extensions/2.0/Khronos/KHR_texture_transform)。
扩展指定的坐标集优先级由导入方解析。UV0 保持位置 2，切线位置 3，增加位置 4
的 float2 UV1，保留 8–15 给实例。双 UV 路径要求 UV0 和 UV1，缺失时明确报错。
法线槽要求与最终坐标匹配的切线基，首轮对无法确认匹配的 UV1、旋转或镜像
法线贴图拒绝并给出诊断，禁止静默使用 UV0 切线。

纯色保留原块，贴图在同一绑定追加独立反射的坐标字段，核对两个目标的偏移和绑定。
更新布局时显式校验并重新生成相关程序及归档，
禁止将旧布局当作新布局读取。坐标选择和变换作为数据传入。

## 程序预算

P1 基线 `src/standard/shader_programs.h` 的完整表有 42 个逻辑组合，其中 Forward 为
4 种输入 × 4 条光照路径 × 2 种混合入口，共 32 个。普通与混合入口共享片元代码。
逻辑组合数、独立字节码数、管线数和归档大小应分别统计。

- P2 优先在现有 Forward 入口上特化遮罩，保留 `granit_blend`，新增 UV0 遮罩
  投影和拾取各一组。P3 用光栅状态和面向输入，P4 复用现有混合入口。
- P5 若双 UV 必须独立顶点入口，预算增加 3 × 4 × 2 个主路径组合及 2 个辅助组合。
  全表目标不超过 70 个，按需裁剪。避免按五槽坐标选择枚举 32 套程序。
- 预算是估算。先验证 SPIR-V 与 WGSL 的特化、丢弃、跨阶段接口和深度行为，
  比较相同裁剪配置下的归档与管线创建数量。若超预算，先定位重复代码和接口差异。
