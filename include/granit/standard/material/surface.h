// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/material.h>

namespace granit::rendering {
/** 标准表面常量。默认值与模板一致，颜色使用线性空间。 */
struct surface_values {
  caors::vec4 base_color{1, 1, 1, 1};
  caors::vec3 emission{0, 0, 0};
  float metallic{}, roughness{1}, occlusion{1}, normal_scale{1}, alpha_cutoff{0.5f};
};
/** 标准颜色材质。逻辑 ID 与 Slang 成员偏移独立，供标准或用户片元入口使用。 */
struct standard_surface {
  static constexpr auto base_color = parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa01");
  static constexpr auto emission_metallic =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa02");
  static constexpr auto surface_factors =
      parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa03");
  /** 按三个标准 GUID 原子覆盖全部常量，不修改透明模式。失败保留修订及候选。 */
  [[nodiscard]] static material_result<void> apply(material_instance&, const surface_values&);
  [[nodiscard]] static bool matches(const material_template&) noexcept;
  /** 按完整程序创建标准材质，模板保留库快照。 */
  [[nodiscard]] static material_result<material_template> create(gpu::shader_program program);
  /** 校验目标对应的完整入口反射。失败不发起设备请求。 */
  [[nodiscard]] static material_result<material_template>
  create(gpu::shader_library library, std::string_view shader, std::string_view entry = "main");
};
} // namespace granit::rendering
