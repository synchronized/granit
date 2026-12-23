// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../rendering/draw_access.h"
#include <algorithm>
#include <granit/standard/material/surface.h>

namespace granit::rendering {
namespace {
const parameter_desc surface_fields[] = {
    {standard_surface::base_color, "base_color", "base_color", caors::vec4{1, 1, 1, 1}},
    {standard_surface::emission_metallic, "emission_metallic", "emission_metallic", caors::vec4{}},
    {standard_surface::surface_factors, "surface_factors", "surface_factors",
     caors::vec4{1, 1, 1, 0.5f}}};

bool surface_layout(const gpu::reflected_entry* info) noexcept {
  if (!info || info->bindings.size() != 1 || info->members.size() != 3)
    return false;
  auto& binding = info->bindings.front();
  if (binding.group || binding.binding || binding.kind != gpu::binding_kind::uniform_buffer ||
      binding.min_size != 48 || binding.visibility != gpu::shader_stage::fragment)
    return false;
  for (std::size_t i = 0; i < std::size(surface_fields); ++i) {
    auto f = std::ranges::find(info->members, surface_fields[i].member, &gpu::shader_member::name);
    if (f == info->members.end() || f->size != 16 || f->count != 1 || f->offset != 16 * i ||
        f->alignment != 16 || f->stride)
      return false;
  }

  return true;
}
}
material_result<void> standard_surface::apply(material_instance& instance,
                                              const surface_values& v) {
  const parameter_edit edits[] = {
      {base_color, v.base_color},
      {emission_metallic, caors::vec4{v.emission.x, v.emission.y, v.emission.z, v.metallic}},
      {surface_factors, caors::vec4{v.roughness, v.occlusion, v.normal_scale, v.alpha_cutoff}}};
  return instance.edit(edits);
}
bool standard_surface::matches(const material_template& t) noexcept {
  if (!surface_layout(detail::draw_access::reflection(t)))
    return false;
  for (auto& p : surface_fields) {
    auto i = std::ranges::find(t.parameters(), p.id, &parameter_desc::id);
    if (i == t.parameters().end() || i->member != p.member ||
        !std::holds_alternative<caors::vec4>(i->initial))
      return false;
  }
  return true;
}
material_result<material_template> standard_surface::create(gpu::shader_program program) {
  auto result = material_template::create(std::move(program),
                                          {.family = "granit.standard_surface",
                                           .parameters = surface_fields,
                                           .alpha = alpha_parameters{base_color, surface_factors}});
  if (result.ok() && !matches(result.value()))
    return caors::unexpected{material_issue::incompatible};
  return result;
}
material_result<material_template> standard_surface::create(gpu::shader_library library,
                                                            std::string_view shader,
                                                            std::string_view entry) {
  auto* artifact = library.find(shader);
  if (!artifact)
    return caors::unexpected{material_issue::invalid_definition};
  auto* info = artifact->reflection.find(entry, gpu::shader_stage::fragment);
  if (!surface_layout(info))
    return caors::unexpected{material_issue::incompatible};
  return material_template::create({.family = "granit.standard_surface",
                                    .library = std::move(library),
                                    .shader = shader,
                                    .entry = entry,
                                    .binding = 0,
                                    .parameters = surface_fields,
                                    .resources = {},
                                    .alpha = alpha_parameters{base_color, surface_factors}});
}
} // namespace granit::rendering
