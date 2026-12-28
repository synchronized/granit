// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <granit/rendering/material_layout.h>
#include <granit/standard/forward/layout.h>

namespace granit::rendering {
/** 标准表面常量。默认值与模板一致，颜色使用线性空间。 */
struct surface_values {
  caors::vec4 base_color{1, 1, 1, 1};
  caors::vec3 emission{0, 0, 0};
  float metallic{}, roughness{1}, occlusion{1}, normal_scale{1}, alpha_cutoff{0.5f};
  /** 转换为一次完整覆盖，供离线 pack 或运行时 edit 使用。 */
  [[nodiscard]] std::array<parameter_edit, 3> edits() const;
};

/** 描述最终使用的贴图，独立于当前驻留状态。 */
struct surface_map_usage {
  bool base_color{}, metallic_roughness{}, normal{}, occlusion{}, emission{};
};
/** 完整表面选项。默认不透明，沿用原光栅状态，各槽使用 UV0 和单位变换。 */
struct surface_options {
  alpha_mode alpha{};
  surface_sidedness sidedness{};
  surface_uvs uv{};

  /** 坐标由模板输入另行校验。 */
  [[nodiscard]] constexpr bool valid_state() const noexcept {
    return alpha >= alpha_mode::opaque && alpha <= alpha_mode::blend &&
           sidedness >= surface_sidedness::unchanged &&
           sidedness <= surface_sidedness::double_sided;
  }
};

/** 标准表面常量契约。只依赖 CPU 布局包，不持有设备或着色器库。 */
struct standard_surface_layout {
  /** 按最终资产的贴图需求选择最小布局，渐进加载时保持选择不变。 */
  [[nodiscard]] static constexpr forward_inputs select_inputs(surface_map_usage usage) noexcept {
    if (usage.normal)
      return forward_inputs::mapped;
    if (usage.metallic_roughness || usage.occlusion || usage.emission)
      return forward_inputs::mapped_no_normal;
    return usage.base_color ? forward_inputs::textured : forward_inputs::basic;
  }
  static constexpr auto base_color = parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa01");
  static constexpr auto emission_metallic =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa02");
  static constexpr auto surface_factors =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa03");
  static constexpr auto base_color_map =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa10");
  static constexpr auto base_color_sampler =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa11");
  static constexpr auto metallic_roughness_map =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa12");
  static constexpr auto metallic_roughness_sampler =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa13");
  static constexpr auto normal_map = parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa14");
  static constexpr auto normal_sampler =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa15");
  static constexpr auto occlusion_map =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa16");
  static constexpr auto occlusion_sampler =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa17");
  static constexpr auto emission_map =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa18");
  static constexpr auto emission_sampler =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa19");
  static constexpr std::uint32_t byte_size = 48;
  static constexpr std::uint32_t mapped_byte_size = byte_size + 10 * 16;
  /** 贴图模板的完整常量覆盖。无效坐标不会生成部分编辑。 */
  [[nodiscard]] static caors::result<std::array<parameter_edit, 13>, material_issue>
  mapped_edits(forward_inputs, const surface_values&, const surface_uvs&);
  /** 字段和名称借用自静态存储，在所属模块卸载前有效。 */
  [[nodiscard]] static material_layout_desc description() noexcept;
  /** 第 1 组基色贴图布局，仅含基色纹理与普通采样器，沿用完整布局的 GUID。 */
  [[nodiscard]] static material_layout_desc textured_description();
  /** 第 1 组标准贴图布局，五对纹理与采样器。资源描述借用至模块卸载。 */
  [[nodiscard]] static material_layout_desc mapped_description();
  /** 保留原绑定号，省略法线及其采样器。 */
  [[nodiscard]] static material_layout_desc mapped_no_normal_description();
  /** 只检查片元入口的指定组第 0 绑定，允许其他绑定及缺少类型的旧反射。 */
  [[nodiscard]] static bool matches_block(const gpu::reflected_entry&, std::uint32_t group = 0,
                                          bool mapped = false) noexcept;
  /** 解析独立常量入口或含视图绑定的标准贴图入口。成功后布局独立于输入，缺少类型返回 missing_type。
   */
  [[nodiscard]] static caors::result<material_layout, layout_error>
  resolve(gpu::shader_format, const gpu::reflected_entry&);

protected:
  /** 校验贴图材质的分组与槽数，具体类型和字段由布局解析器校验。 */
  [[nodiscard]] static caors::result<material_layout_desc, layout_error>
  map_description(gpu::shader_format, const gpu::reflected_entry&);
};

/** 按最终贴图用途检查最小模板、选项和网格。无需设备或驻留纹理。 */
[[nodiscard]] inline forward_layout_issue
check_forward_layout(gpu::vertex_layout layout, forward_inputs inputs, surface_map_usage usage,
                     const surface_options& options) noexcept {
  if (!options.valid_state())
    return forward_layout_issue::invalid_options;
  if (inputs != standard_surface_layout::select_inputs(usage))
    return forward_layout_issue::incompatible_usage;
  return check_forward_layout(layout, inputs, options.uv);
}
} // namespace granit::rendering
