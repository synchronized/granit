// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <string_view>

namespace granit::detail::standard_program {
// 光照路径和材质输入是两个独立条件。组合路径不要求同时打包两条单独路径。
enum feature : unsigned {
  unlit = 1u << 0,
  forward = 1u << 1,
  base_color = 1u << 2,
  pbr = 1u << 3,
  shadow = 1u << 4,
  ibl = 1u << 5,
  sky = 1u << 6,
  canvas = 1u << 7,
  debug = 1u << 8,
  picking = 1u << 9,
  post = 1u << 10,
  cast = 1u << 11,
  combined = 1u << 12,
  tone = 1u << 13,
  skinning = 1u << 14
};
struct combination {
  std::string_view vertex, fragment;
  unsigned required;
};
inline constexpr combination programs[] = {
    {"mesh", "forward", forward},
    {"textured_mesh", "textured_forward", forward | base_color},
    {"textured_mesh", "textured_forward_blend", forward | base_color},
    {"textured_mesh", "textured_ibl", ibl | base_color},
    {"textured_mesh", "textured_ibl_blend", ibl | base_color},
    {"textured_mesh", "textured_shadow_ibl", combined | base_color},
    {"textured_mesh", "textured_shadow_ibl_blend", combined | base_color},
    {"textured_mesh", "textured_shadowed", shadow | base_color},
    {"textured_mesh", "textured_shadowed_blend", shadow | base_color},
    {"textured_mesh", "uv_ibl", ibl | pbr},
    {"textured_mesh", "uv_forward", forward | pbr},
    {"textured_mesh", "uv_forward_blend", forward | pbr},
    {"textured_mesh", "uv_shadowed", shadow | pbr},
    {"textured_mesh", "uv_shadowed_blend", shadow | pbr},
    {"textured_mesh", "uv_ibl_blend", ibl | pbr},
    {"textured_mesh", "uv_shadow_ibl", combined | pbr},
    {"textured_mesh", "uv_shadow_ibl_blend", combined | pbr},
    {"mapped_mesh", "mapped_ibl", ibl | pbr},
    {"mapped_mesh", "mapped_forward", forward | pbr},
    {"mapped_mesh", "mapped_forward_blend", forward | pbr},
    {"mapped_mesh", "mapped_shadowed", shadow | pbr},
    {"mapped_mesh", "mapped_shadowed_blend", shadow | pbr},
    {"mapped_mesh", "mapped_ibl_blend", ibl | pbr},
    {"mapped_mesh", "mapped_shadow_ibl", combined | pbr},
    {"mapped_mesh", "mapped_shadow_ibl_blend", combined | pbr},
    {"mesh", "forward_blend", forward},
    {"mesh", "shadowed", shadow},
    {"mesh", "shadowed_blend", shadow},
    {"mesh", "ibl", ibl},
    {"mesh", "ibl_blend", ibl},
    {"mesh", "shadow_ibl", combined},
    {"mesh", "shadow_ibl_blend", combined},
    {"mesh", "cast", cast},
    {"textured_mesh", "masked_cast", cast},
    {"masked_pick_vertex", "masked_pick", picking},
    {"mesh", "unlit", unlit},
    {"sky_vertex", "sky", sky},
    {"fullscreen", "filmic", tone},
    {"fullscreen", "fxaa", post},
    {"fullscreen", "encode_srgb", post},
    {"canvas_vertex", "canvas_image", canvas},
    {"canvas_vertex", "canvas_solid", canvas},
    {"canvas_world", "canvas_solid", debug},
    {"pick_vertex", "canvas_solid", picking},
    {"skin_mesh", "forward", forward | skinning},
    {"skin_textured_mesh", "textured_forward", forward | base_color | skinning},
    {"skin_textured_mesh", "textured_ibl", ibl | base_color | skinning},
    {"skin_textured_mesh", "textured_shadow_ibl", combined | base_color | skinning},
    {"skin_textured_mesh", "textured_shadowed", shadow | base_color | skinning},
    {"skin_textured_mesh", "uv_ibl", ibl | pbr | skinning},
    {"skin_textured_mesh", "uv_forward", forward | pbr | skinning},
    {"skin_textured_mesh", "uv_shadowed", shadow | pbr | skinning},
    {"skin_textured_mesh", "uv_shadow_ibl", combined | pbr | skinning},
    {"skin_mapped_mesh", "mapped_ibl", ibl | pbr | skinning},
    {"skin_mapped_mesh", "mapped_forward", forward | pbr | skinning},
    {"skin_mapped_mesh", "mapped_shadowed", shadow | pbr | skinning},
    {"skin_mapped_mesh", "mapped_shadow_ibl", combined | pbr | skinning},
    {"skin_mesh", "shadowed", shadow | skinning},
    {"skin_mesh", "ibl", ibl | skinning},
    {"skin_mesh", "shadow_ibl", combined | skinning},
    {"skin_cast", "cast", cast | skinning},
    {"skin_masked_cast", "masked_cast", cast | skinning},
    {"skin_masked_pick_vertex", "masked_pick", picking | skinning},
    {"skin_pick_vertex", "canvas_solid", picking | skinning},
};
inline constexpr std::string_view headers[] = {
    "skin",    "mask_pass",   "cast",          "pick_vertex", "mapped_direct", "maps",     "mesh",
    "effects", "environment", "shadow_filter", "ibl",         "surface",       "lighting", "pbr"};
} // namespace granit::detail::standard_program
