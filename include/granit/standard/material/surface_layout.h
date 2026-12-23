// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <granit/rendering/material_layout.h>

namespace granit::rendering {
/** 标准表面常量。默认值与模板一致，颜色使用线性空间。 */
struct surface_values {
  caors::vec4 base_color{1, 1, 1, 1};
  caors::vec3 emission{0, 0, 0};
  float metallic{}, roughness{1}, occlusion{1}, normal_scale{1}, alpha_cutoff{0.5f};
  /** 转换为一次完整覆盖，供离线 pack 或运行时 edit 使用。 */
  [[nodiscard]] std::array<parameter_edit, 3> edits() const;
};

/** 标准表面常量契约。只依赖 CPU 布局包，不持有设备或着色器库。 */
struct standard_surface_layout {
  static constexpr auto base_color = parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa01");
  static constexpr auto emission_metallic =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa02");
  static constexpr auto surface_factors =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa03");
  static constexpr std::uint32_t byte_size = 48;
  /** 字段和名称借用自静态存储，在所属模块卸载前有效。 */
  [[nodiscard]] static material_layout_desc description() noexcept;
  /** 只检查片元入口的指定组第 0 绑定，允许其他绑定及缺少类型的旧反射。 */
  [[nodiscard]] static bool matches_block(const gpu::reflected_entry&,
                                          std::uint32_t group = 0) noexcept;
  /** 严格解析仅含标准表面的片元入口。成功后布局独立于输入，缺少类型返回 missing_type。 */
  [[nodiscard]] static caors::result<material_layout, layout_error>
  resolve(gpu::shader_format, const gpu::reflected_entry&);
};
} // namespace granit::rendering
