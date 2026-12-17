// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#ifdef GRANIT_TEST_PORTABLE_HEADER
#include GRANIT_TEST_PORTABLE_HEADER
#else
#include "portable.h"
#endif
#include <granit/gpu/shader_library.h>
#include <vector>

namespace granit_examples {
namespace gpu = granit::gpu;
// 宿主工具已逐项比较两种目标的实际布局。制品携带原始逻辑名称。
inline gpu::shader_library library() {
  constexpr auto stage = gpu::shader_stage::fragment;
  gpu::shader_binding bindings[] = {{0, 0, gpu::binding_kind::uniform_buffer, stage, 48}};
  gpu::shader_member members[] = {{"base_color", 0, 0, 0, 16, 16},
                                  {"emission_metallic", 0, 0, 16, 16, 16},
                                  {"surface_factors", 0, 0, 32, 16, 16}};
  gpu::reflected_entry entries[] = {{"main", stage, bindings, members}};
  gpu::reflected_entry vertex[] = {{"main", gpu::shader_stage::vertex}};
  auto info = gpu::shader_reflection::create(entries).value();
  gpu::shader_binding lit_bindings[] = {bindings[0],
                                        {0, 1, gpu::binding_kind::uniform_buffer, stage, 1040}};
  gpu::shader_member lit_fields[] = {
      members[0], members[1], members[2], {"rows", 0, 1, 0, 16, 16, 16, 65}};
  gpu::reflected_entry lit_entries[] = {{"main", stage, lit_bindings, lit_fields}};
  auto lit_info = gpu::shader_reflection::create(lit_entries).value();
  gpu::shader_binding extended[] = {lit_bindings[0],
                                    lit_bindings[1],
                                    {0, 2, gpu::binding_kind::uniform_buffer, stage, 320},
                                    {0, 3, gpu::binding_kind::texture_2d, stage},
                                    {0, 4, gpu::binding_kind::texture_2d, stage},
                                    {0, 5, gpu::binding_kind::texture_2d, stage},
                                    {0, 6, gpu::binding_kind::texture_2d, stage}};
  gpu::shader_member fields[] = {
      members[0], members[1], members[2], lit_fields[3], {"rows", 0, 2, 0, 16, 16, 16, 20}};
  gpu::reflected_entry shadow_entry[] = {{"main", stage, extended, fields}},
                       cast_entry[] = {{"main", stage}};
  auto env_info = [&](bool mesh_input, bool shadow) {
    std::vector<gpu::shader_binding> bs;
    std::vector<gpu::shader_member> ms;
    if (mesh_input) {
      bs.assign(extended, extended + (shadow ? 7 : 2));
      ms.assign(fields, fields + (shadow ? 5 : 4));
    }
    bs.push_back({0, 7, gpu::binding_kind::uniform_buffer, stage, 96});
    bs.push_back({0, 8, gpu::binding_kind::texture_2d, stage});
    ms.push_back({"rows", 0, 7, 0, 16, 16, 16, 6});
    gpu::reflected_entry e[] = {{"main", stage, bs, ms}};
    return gpu::shader_reflection::create(e).value();
  };
#ifdef __EMSCRIPTEN__
  auto pick_vertex = gpu::shader_code::wgsl(portable::pick_vertex_text);
  auto canvas_world = gpu::shader_code::wgsl(portable::canvas_world_text);
  auto canvas_vertex = gpu::shader_code::wgsl(portable::canvas_vertex_text);
  auto canvas_image = gpu::shader_code::wgsl(portable::canvas_image_text);
  auto canvas_solid = gpu::shader_code::wgsl(portable::canvas_solid_text);
  auto fullscreen = gpu::shader_code::wgsl(portable::fullscreen_text);
  auto filmic = gpu::shader_code::wgsl(portable::filmic_text);
  auto fxaa = gpu::shader_code::wgsl(portable::fxaa_text);
  auto encode_srgb = gpu::shader_code::wgsl(portable::encode_srgb_text);
  auto sky_vertex = gpu::shader_code::wgsl(portable::sky_vertex_text);
  auto sky = gpu::shader_code::wgsl(portable::sky_text);
  auto ibl = gpu::shader_code::wgsl(portable::ibl_text);
  auto shadow_ibl = gpu::shader_code::wgsl(portable::shadow_ibl_text);
  auto forward_blend = gpu::shader_code::wgsl(portable::forward_blend_text);
  auto shadowed_blend = gpu::shader_code::wgsl(portable::shadowed_blend_text);
  auto ibl_blend = gpu::shader_code::wgsl(portable::ibl_blend_text);
  auto shadow_ibl_blend = gpu::shader_code::wgsl(portable::shadow_ibl_blend_text);
  auto cast = gpu::shader_code::wgsl(portable::cast_text);
  auto shadowed = gpu::shader_code::wgsl(portable::shadowed_text);
  auto distant = gpu::shader_code::wgsl(portable::distant_text);
  auto lit = gpu::shader_code::wgsl(portable::lit_text);
  auto mesh = gpu::shader_code::wgsl(portable::mesh_text);
  auto forward = gpu::shader_code::wgsl(portable::forward_text);
  auto vs = gpu::shader_code::wgsl(portable::triangle_text);
  auto base = gpu::shader_code::wgsl(portable::unlit_text);
  auto custom = gpu::shader_code::wgsl(portable::custom_text);
#else
  auto pick_vertex = gpu::shader_code::validated_spirv(portable::pick_vertex_words);
  auto canvas_world = gpu::shader_code::validated_spirv(portable::canvas_world_words);
  auto canvas_vertex = gpu::shader_code::validated_spirv(portable::canvas_vertex_words);
  auto canvas_image = gpu::shader_code::validated_spirv(portable::canvas_image_words);
  auto canvas_solid = gpu::shader_code::validated_spirv(portable::canvas_solid_words);
  auto fullscreen = gpu::shader_code::validated_spirv(portable::fullscreen_words);
  auto filmic = gpu::shader_code::validated_spirv(portable::filmic_words);
  auto fxaa = gpu::shader_code::validated_spirv(portable::fxaa_words);
  auto encode_srgb = gpu::shader_code::validated_spirv(portable::encode_srgb_words);
  auto sky_vertex = gpu::shader_code::validated_spirv(portable::sky_vertex_words);
  auto sky = gpu::shader_code::validated_spirv(portable::sky_words);
  auto ibl = gpu::shader_code::validated_spirv(portable::ibl_words);
  auto shadow_ibl = gpu::shader_code::validated_spirv(portable::shadow_ibl_words);
  auto forward_blend = gpu::shader_code::validated_spirv(portable::forward_blend_words);
  auto shadowed_blend = gpu::shader_code::validated_spirv(portable::shadowed_blend_words);
  auto ibl_blend = gpu::shader_code::validated_spirv(portable::ibl_blend_words);
  auto shadow_ibl_blend = gpu::shader_code::validated_spirv(portable::shadow_ibl_blend_words);
  auto cast = gpu::shader_code::validated_spirv(portable::cast_words);
  auto shadowed = gpu::shader_code::validated_spirv(portable::shadowed_words);
  auto distant = gpu::shader_code::validated_spirv(portable::distant_words);
  auto lit = gpu::shader_code::validated_spirv(portable::lit_words);
  auto mesh = gpu::shader_code::validated_spirv(portable::mesh_words);
  auto forward = gpu::shader_code::validated_spirv(portable::forward_words);
  auto vs = gpu::shader_code::validated_spirv(portable::triangle_words);
  auto base = gpu::shader_code::validated_spirv(portable::unlit_words);
  auto custom = gpu::shader_code::validated_spirv(portable::custom_words);
#endif
  gpu::shader_binding post_fields[] = {{0, 0, gpu::binding_kind::texture_2d, stage},
                                       {0, 1, gpu::binding_kind::uniform_buffer, stage, 16}};
  gpu::shader_member setting[] = {{"settings", 0, 1, 0, 16, 16, 16, 1}};
  gpu::reflected_entry post_entry[] = {{"main", stage, post_fields, setting}};
  gpu::shader_binding image_fields[] = {{0, 0, gpu::binding_kind::texture_2d, stage},
                                        {0, 1, gpu::binding_kind::sampler, stage}};
  gpu::reflected_entry image_entry[] = {{"main", stage, image_fields}};
  gpu::shader_artifact artifacts[] = {
      {"pick_vertex", pick_vertex, gpu::shader_reflection::create(vertex).value()},
      {"canvas_world", canvas_world, gpu::shader_reflection::create(vertex).value()},
      {"canvas_vertex", canvas_vertex, gpu::shader_reflection::create(vertex).value()},
      {"canvas_image", canvas_image, gpu::shader_reflection::create(image_entry).value()},
      {"canvas_solid", canvas_solid, gpu::shader_reflection::create(cast_entry).value()},
      {"fullscreen", fullscreen, gpu::shader_reflection::create(vertex).value()},
      {"filmic", filmic, gpu::shader_reflection::create(post_entry).value()},
      {"fxaa", fxaa, gpu::shader_reflection::create(post_entry).value()},
      {"encode_srgb", encode_srgb, gpu::shader_reflection::create(post_entry).value()},
      {"triangle", vs, gpu::shader_reflection::create(vertex).value()},
      {"distant", distant, gpu::shader_reflection::create(vertex).value()},
      {"mesh", mesh, gpu::shader_reflection::create(vertex).value()},
      {"sky_vertex", sky_vertex, gpu::shader_reflection::create(vertex).value()},
      {"sky", sky, env_info(false, false)},
      {"ibl", ibl, env_info(true, false)},
      {"shadow_ibl", shadow_ibl, env_info(true, true)},
      {"forward", forward, lit_info},
      {"forward_blend", forward_blend, lit_info},
      {"shadowed_blend", shadowed_blend, gpu::shader_reflection::create(shadow_entry).value()},
      {"ibl_blend", ibl_blend, env_info(true, false)},
      {"shadow_ibl_blend", shadow_ibl_blend, env_info(true, true)},
      {"cast", cast, gpu::shader_reflection::create(cast_entry).value()},
      {"shadowed", shadowed, gpu::shader_reflection::create(shadow_entry).value()},
      {"lit", lit, lit_info},
      {"unlit", base, info},
      {"custom", custom, info}};
  return gpu::shader_library::load(artifacts).value();
}
} // namespace granit_examples
