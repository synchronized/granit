// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <string_view>

namespace granit::detail::standard_program {
// 宿主构建的标准图形程序，阶段名同时作为源文件名和库内别名。
struct combination {
  std::string_view vertex, fragment;
};
inline constexpr combination programs[] = {{"mesh", "forward"},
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
    "effects", "environment", "shadow_filter", "ibl", "surface", "lighting", "pbr"};
} // namespace granit::detail::standard_program
