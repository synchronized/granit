// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/material.h>
#include <granit/standard/forward/layout.h>
#include <granit/standard/material/surface_layout.h>

namespace granit::rendering {
/** 一个贴图槽。两项同时提供，颜色贴图使用 sRGB 视图，数据贴图使用线性视图。 */
struct surface_map {
  gpu::texture_view_ref view;
  gpu::sampler_ref sampler;
};
/** 未提供的槽在完整覆盖时清除。 */
struct surface_maps {
  std::optional<surface_map> base_color, metallic_roughness, normal, occlusion, emission;
};
/** 按设备共享的中性输入。白色为全一，平坦法线为线性 (0.5, 0.5, 1)。 */
struct surface_defaults {
  gpu::texture_view_ref white, flat_normal;
  gpu::sampler_ref sampler;
};

/** 每个设备可共享一份。按视图、纹理的顺序释放，重建设备后重新创建。 */
struct surface_default_resources {
  gpu::texture white, flat_normal;
  gpu::texture_view white_view, normal_view;
  gpu::sampler sampler;
  /** 借用至本对象释放。 */
  [[nodiscard]] surface_defaults refs() const& noexcept {
    return {white_view.ref(), normal_view.ref(), sampler.ref()};
  }
  surface_defaults refs() const&& = delete;
};

/** 标准颜色材质。逻辑 ID 与 Slang 成员偏移独立，供标准或用户片元入口使用。 */
struct standard_surface : standard_surface_layout {
  using standard_surface_layout::select_inputs;
  [[nodiscard]] static constexpr forward_inputs select_inputs(const surface_maps& maps) noexcept {
    return select_inputs(surface_map_usage{bool(maps.base_color), bool(maps.metallic_roughness),
                                           bool(maps.normal), bool(maps.occlusion),
                                           bool(maps.emission)});
  }
  /** 按三个标准 GUID 原子覆盖全部常量，不修改透明模式。失败保留修订及候选。 */
  [[nodiscard]] static material_result<void> apply(material_instance&, const surface_values&);
  /** 更新常量与贴图，保留已有坐标选择及变换。 */
  [[nodiscard]] static material_result<void> apply(const gpu::device&, material_instance&,
                                                   const surface_values&, const surface_maps&);
  /** 一次提交常量、坐标及贴图覆盖。成功后实例保活已选资源，失败保留原候选。 */
  [[nodiscard]] static material_result<void> apply(const gpu::device&, material_instance&,
                                                   const surface_values&, const surface_maps&,
                                                   const surface_uvs&);
  /** 完整替换纯色标准材质。拒绝贴图模板和非默认坐标。失败保留修订和候选。 */
  [[nodiscard]] static material_result<void> apply_full(material_instance&, const surface_values&,
                                                        const surface_options&);
  /** 设备线程一次替换标准贴图材质的常量、资源、坐标和状态。缺省槽清除覆盖。
   * 实例保活已选资源。实际变化只增一次修订，失败或无变化保留原候选。 */
  [[nodiscard]] static material_result<void> apply_full(const gpu::device&, material_instance&,
                                                        const surface_values&, const surface_maps&,
                                                        const surface_options&);
  /** 仅为未覆盖项补齐中性资源。调用方保活缺省输入至发布，不改变逻辑修订。 */
  [[nodiscard]] static material_result<prepared_material>
  prepare(const gpu::device&, material_instance&, surface_defaults);
  [[nodiscard]] static bool matches(const material_template&) noexcept;
  /** 按几何输入从标准归档选择材质模板。无需设备，成功后模板保留库快照。
   * 不要求 IBL。缺少对应程序或布局不符时失败，不回退到另一种输入。 */
  [[nodiscard]] static material_result<material_template> create(const gpu::shader_library&,
                                                                 forward_inputs);
  /** 按完整程序创建标准材质，模板保留库快照。 */
  [[nodiscard]] static material_result<material_template> create(gpu::shader_program program);
  /** 校验目标对应的完整入口反射。失败不发起设备请求。 */
  [[nodiscard]] static material_result<material_template>
  create(gpu::shader_library library, std::string_view shader, std::string_view entry = "main");
};
} // namespace granit::rendering
