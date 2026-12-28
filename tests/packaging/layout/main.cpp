// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/standard/forward/layout.h>
#include <granit/standard/material/surface_layout.h>

int main() {
  namespace rd = granit::rendering;
  namespace gpu = granit::gpu;
  constexpr gpu::vertex_stream_layout streams[] = {{24}};
  constexpr gpu::vertex_attribute attrs[] = {{0, 0, 0, gpu::vertex_format::float3},
                                             {1, 0, 12, gpu::vertex_format::float3}};
  static_assert(rd::check_forward_layout(gpu::vertex_layout{streams, attrs}) ==
                rd::forward_layout_issue::none);
  using schema = rd::standard_surface_layout;
  using enum rd::forward_layout_issue;
  constexpr gpu::vertex_stream_layout dual[] = {{40}};
  gpu::vertex_attribute fields[] = {attrs[0],
                                    attrs[1],
                                    {2, 0, 24, gpu::vertex_format::float2},
                                    {4, 0, 32, gpu::vertex_format::float2}};
  rd::surface_uvs uv{};
  uv.base_color.set = rd::surface_uv_set::uv1;
  auto inputs = schema::select_inputs({.base_color = true});
  auto check = [&](unsigned count) {
    return rd::check_forward_layout(gpu::vertex_layout{dual, std::span(fields).first(count)},
                                    inputs, uv);
  };
  if (check(4) != none || check(3) != missing_uv1 || check(2) != missing_uv ||
      !schema::mapped_edits(inputs, {}, uv))
    return 3;
  rd::surface_options options{rd::alpha_mode::mask, rd::surface_sidedness::double_sided, uv};
  const gpu::vertex_layout mesh{dual, fields};
  if (rd::check_forward_layout(mesh, inputs, {.base_color = true}, options) != none ||
      rd::check_forward_layout(mesh, inputs, {.normal = true}, options) != incompatible_usage ||
      rd::check_forward_layout({streams, attrs}, rd::forward_inputs::basic, {}, {}) != none)
    return 5;
  options.alpha = static_cast<rd::alpha_mode>(-1);
  if (rd::check_forward_layout(mesh, inputs, {.base_color = true}, options) != invalid_options)
    return 6;
  fields[3].format = gpu::vertex_format::float3;
  fields[3].offset = 24;
  if (check(4) != invalid_uv1)
    return 4;
  uv.emission.rotation = 1;
  if (check(4) != invalid_transform || schema::mapped_edits(inputs, {}, uv))
    return 5;
  const gpu::shader_binding surface{0, 0, gpu::binding_kind::uniform_buffer,
                                    gpu::shader_stage::fragment, 48};
  gpu::shader_member members[] = {
      {"base_color", 0, 0, 0, 16, 16, 0, 1, {}, gpu::scalar_kind::float32, 4},
      {"emission_metallic", 0, 0, 16, 16, 16, 0, 1, {}, gpu::scalar_kind::float32, 4},
      {"surface_factors", 0, 0, 32, 16, 16, 0, 1, {}, gpu::scalar_kind::float32, 4}};
  gpu::reflected_entry entry{"fs", gpu::shader_stage::fragment, {&surface, 1}, members};
  for (auto target : {gpu::shader_format::spirv, gpu::shader_format::wgsl}) {
    auto layout = schema::resolve(target, entry);
    if (!layout || !layout.value().field(schema::base_color) ||
        layout.value().pack(rd::surface_values{}.edits()).value().size() != 48)
      return 2;
  }
  const gpu::shader_binding block{0, 0, gpu::binding_kind::uniform_buffer,
                                  gpu::shader_stage::fragment, 16};
  const gpu::shader_member field{"gain", 0, 0, 0, 4, 4, 0, 1, {}, gpu::scalar_kind::float32, 1};
  const rd::parameter_desc gain{caors::guid::from_bytes({1}), "gain", "gain", 0.5f};
  auto result = rd::material_layout::resolve(
      gpu::shader_format::spirv, {"main", gpu::shader_stage::fragment, {&block, 1}, {&field, 1}},
      {"surface", {&gain, 1}});
  return result.ok() && result.value().pack().value().size() == 16 ? 0 : 1;
}
