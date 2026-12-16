<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Granit contributors -->

# Material

Material 实例由材质归档创建，保存已验证的参数布局、GPU 绑定和当前参数值。它属于高级
Render Pipeline component，不取代核心 Renderer 的 Shader、Pipeline 或 Bind Group 接口。

## 公共入口

- C：`<granit/pipeline/material.h>`。
- C++20：`<granit/pipeline/material.hpp>`，使用 move-only 的 `granit::material_instance`、
  `granit::material_desc` 和 `granit::material_parameter_update`。
- 所属 CMake component：`RenderPipeline`，目标为 `granit::render_pipeline`。

`granit_material_parameter_id` 根据参数名生成稳定 ID。C++ 用户可以使用
`granit::material_parameter_id`。参数更新支持标量、向量、矩阵、Texture View 和 Sampler。

## 标准 PBR Schema

`<granit/pipeline/pbr_material.h>` 和对应 C++20 头公开标准 PBR Shader 的稳定消费契约，包括：

- 基础颜色、金属度、感知粗糙度、法线、遮蔽、发光和调试显示的参数名与常量偏移；
- 五类纹理及其各自 Sampler 的固定 Binding，以及 `pbr_texture_mask` 特性位；
- Position、Normal、Tangent、UV0、UV1 和可选线性 RGBA 顶点色的标准 Vertex Location；
- `granit_pbr_validate_vertex_layout`，用于在创建资产前按纹理掩码和 UV1 选择检查布局；
- `granit_pbr_material_variant_key`，用于从纹理掩码、Alpha 模式、双面语义和 UV1 布局取得稳定
  Variant Key。

这些值是公共标准 PBR 模板和内置实现共同使用的权威定义。上游仍拥有自己的材质语义和资产身份，
只需在 GPU 实例边界映射到该 Schema；不需要包含 `legacy/src/material` 私有头文件。

RenderPipeline 资产根目录下的 `materials/pbr_standard.grmat` 是对应的标准材质模板。其模板版本由
`GRANIT_PBR_MATERIAL_TEMPLATE_VERSION` 标识，归档内容身份由
`GRANIT_PBR_MATERIAL_CONTENT_HASH_HEX` 固定；Shader 引用与同一资产根目录中的标准 PBR Shader
配套发布。项目内权威源是 `legacy/assets/sources/materials/pbr_standard.grmat.json`，Model Viewer 也消费该模板。

## 创建与更新

- 使用 `GRANIT_MATERIAL_DESC_INIT` 初始化创建描述。
- `archive_data` 及其长度描述材质归档；数据只需在创建调用期间有效。
- v6 归档只保存 Shader 内容 ID 和 implementation 选择。`shader_library` 指定包含这些 Shader 的
  Library；Renderer 在
  首次需要对应 Pipeline 时选择当前后端载荷。缺少 Library 或内容 ID 返回
  `GRANIT_ERROR_NOT_READY`。
- `granit_material_desc` 可以通过 `shader_libraries` 和数量同时提供多个
  `implementation -> Shader Library` 映射；旧的 `shader_library` 字段仍表示 implementation 1 的
  单库快捷路径。映射数组由调用方持有，创建调用返回后仍须保持各 Library 有效，直到 Material 销毁。
- `implementation` 为零时默认选择 Bind Group implementation；指定非零值时选择对应实现。请求
  Resource Table 但当前 Renderer 不支持原生资源表时，若归档包含 Bind Group implementation，
  Material 自动回退到 Bind Group；没有合法回退则返回不支持。
- 源 JSON 的 implementation 可以额外声明 `shader_library` 别名。未指定逐 Shader
  `implementation` 时，AssetTools 会按相同的 Shader/variant 自动生成各 implementation 的引用；
  该别名只影响构建期载荷解析，不改变公共材质参数或运行时 API。
- 源 JSON 的 `binding_groups` 显式声明 Pipeline Layout 使用的连续绑定组。顺序固定为 `frame`、
  `material`、`object`、`lighting`；前两组必需，使用 `lighting` 时也必须包含 `object`。Unlit 通常
  使用前三组，标准 PBR 使用全部四组。
- v6 源 JSON 的每个 Shader 引用声明 `library`、`shader` 和可选的 `variant` 逻辑名称。Material
  Tool 必须通过一个或多个 `--shader-library <file.grshlib>` 参数读取 Shader Library，并在打包时
  解析为内容 ID、阶段和入口点。未知名称、重复 Library 或无效阶段组合会使构建失败；最终 v5
  归档不保存逻辑名称或 Library 路径。
- `initial_updates` 在创建时整体应用；任何一步失败都不会产生 Material 句柄。
- `granit_material_update` 批量更新参数。整批更新具有事务性：失败时保留原状态。
- 空更新批次合法，可用于显式刷新或保持统一调用路径。

C++20 描述通过 `std::span` 借用归档和初始更新。数值参数使用
`material_parameter_update::value()`，Texture View 与 Sampler 分别使用 `texture_binding()` 和
`sampler_binding()`；资源由对应对象的 `ref()` 提供。Material 预热接收
`material_pipeline_warmup_desc` 和 `pipeline_warmup_batch::ref()`，无需传递裸句柄。

参数 ID 必须来自同一材质布局，类型和数据尺寸必须与归档元数据一致。Texture View 和 Sampler
必须属于同一 Renderer，并在 Material 使用期间保持有效。

## 静态功能与动态参数

材质归档使用 Pass 和 Feature 组成稳定变体键。只有会改变 Shader 代码、绑定布局、顶点输入或
固定 Pipeline 状态的选择进入变体键：

- `pbr_texture_mask` 决定无纹理、普通纹理或法线贴图 Shader 结构，并决定是否要求 UV0 和 Tangent；
- `pbr_uses_uv1` 只表示顶点布局包含 UV1；五个纹理槽实际选择 UV0/UV1 的位掩码存放在
  `uv1_mask` 材质常量中，不扩展为 32 个 Shader 变体；
- `pbr_vertex_color` 表示布局包含 `COLOR_0`；Shader 将其与基础色因子和基础色纹理相乘，缺少
  顶点色的布局使用独立变体并等价于白色；
- Alpha 模式决定深度写入、混合和 Alpha Cutoff Shader；
- 双面语义决定剔除状态；背面片元使用面朝向修正法线和切线基；
- Shadow 与 Unlit 是独立 Pass，分别选择对应 Shader 和 Pipeline 状态；
- 阴影、IBL 和灯光等会改变 Shader 资源契约的能力属于静态功能。

颜色、金属度、粗糙度、发光强度、逐槽 UV 选择，以及 Texture View 和五个独立 Sampler 句柄，
都是动态参数。
`granit_material_update` 只事务式替换常量或资源绑定，不重新选择变体，也不创建 Graphics Pipeline。
因此，启用或禁用一种纹理功能必须选择已有的 `pbr_texture_mask` 变体；在同一纹理功能内更换贴图
只更新资源句柄。缺少贴图时，上层资产导入器应绑定与该功能契约匹配的中性默认资源。

标准 PBR 的 `opaque` 和 `mask` 都在不透明阶段写入深度。`blend` 使用独立的 `transparent`
Pass，保持深度测试但关闭深度写入；Fragment Shader 输出预乘 Alpha，Pipeline 使用
`ONE / ONE_MINUS_SRC_ALPHA` 颜色与 Alpha 混合。`mask` 使用
`alpha_cutoff` 对基础色因子与基础色纹理组合后的 Alpha 执行一次裁剪，阴影 Pass 使用同一参数和
纹理形成一致轮廓。双面 Variant 关闭剔除；单面负缩放实例由 RenderPipeline 自动选择相反正面
绕序。调用方把 `granit_pbr_material_variant_key` 的结果写入 Draw Binding 的 `variant`，无需为
反射实例生成另一个 Variant Key。`blend` 首版不投射阴影。

## 所有权与生命周期

- Material 拥有自身的参数状态和 GPU 实例。
- Material 不拥有更新中引用的 Texture View 或 Sampler。
- Material 不拥有 Shader Library 或其归档字节，但在自身生命周期内保留 Library 引用。因此
  `granit_shader_library_destroy` 会返回 `GRANIT_ERROR_RESOURCE_IN_USE`，调用方应先销毁 Material，
  并保证归档字节保持有效且不变。
- 销毁后句柄立即失效；重复销毁、跨 Renderer 使用或更新旧句柄返回无效句柄错误。

## 线程安全

不同 Material 可以并发更新。同一 Material 的更新不能彼此并发，也不能与销毁并发。渲染正在
读取 Material 时，不应更新或销毁该 Material。

Shader Library 的归档字节在借用期间不可修改；不同线程只可并发读取。
