// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/material.h>
#include <granit/standard/material/surface_layout.h>

namespace granit::rendering {
/** 标准颜色材质。逻辑 ID 与 Slang 成员偏移独立，供标准或用户片元入口使用。 */
struct standard_surface : standard_surface_layout {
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
