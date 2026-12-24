// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <string_view>

namespace granit::detail::standard_program {
// 宿主构建的标准图形程序，片元别名的 _blend 后缀只标记混合模式。
struct combination {
  std::string_view vertex, fragment;
};
inline constexpr combination programs[] = {{"mesh", "forward"},
                                           {"textured_mesh", "textured_forward"},
                                           {"textured_mesh", "textured_forward_blend"},
                                           {"textured_mesh", "textured_ibl"},
                                           {"textured_mesh", "textured_ibl_blend"},
                                           {"textured_mesh", "textured_shadow_ibl"},
                                           {"textured_mesh", "textured_shadow_ibl_blend"},
                                           {"textured_mesh", "textured_shadowed"},
                                           {"textured_mesh", "textured_shadowed_blend"},
                                           {"mapped_mesh", "mapped_ibl"},
                                           {"mapped_mesh", "mapped_forward"},
                                           {"mapped_mesh", "mapped_forward_blend"},
                                           {"mapped_mesh", "mapped_shadowed"},
                                           {"mapped_mesh", "mapped_shadowed_blend"},
                                           {"mapped_mesh", "mapped_ibl_blend"},
                                           {"mapped_mesh", "mapped_shadow_ibl"},
                                           {"mapped_mesh", "mapped_shadow_ibl_blend"},

                                           {"mesh", "forward_blend"},
                                           {"mesh", "shadowed"},
                                           {"mesh", "shadowed_blend"},
                                           {"mesh", "ibl"},
                                           {"mesh", "ibl_blend"},
                                           {"mesh", "shadow_ibl"},
                                           {"mesh", "shadow_ibl_blend"},
                                           {"mesh", "cast"},
                                           {"mesh", "unlit"},
                                           {"sky_vertex", "sky"},
                                           {"fullscreen", "filmic"},
                                           {"fullscreen", "fxaa"},
                                           {"fullscreen", "encode_srgb"},
                                           {"canvas_vertex", "canvas_image"},
                                           {"canvas_vertex", "canvas_solid"},
                                           {"canvas_world", "canvas_solid"},
                                           {"pick_vertex", "canvas_solid"}};
inline constexpr std::string_view headers[] = {
    "mapped_direct", "maps", "mesh",    "effects",  "environment",
    "shadow_filter", "ibl",  "surface", "lighting", "pbr"};
} // namespace granit::detail::standard_program
