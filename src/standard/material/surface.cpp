// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../rendering/draw_access.h"
#include <algorithm>
#include <granit/standard/material/surface.h>

namespace granit::rendering {
namespace {
bool surface_layout(const gpu::reflected_entry* info) noexcept {
  return info && info->bindings.size() == 1 && info->members.size() == 3 &&
         standard_surface_layout::matches_block(*info);
}
}
material_result<void> standard_surface::apply(material_instance& instance,
                                              const surface_values& v) {
  return instance.edit(v.edits());
}
bool standard_surface::matches(const material_template& t) noexcept {
  if (!surface_layout(detail::draw_access::reflection(t)))
    return false;
  for (auto& p : description().parameters) {
    auto i = std::ranges::find(t.parameters(), p.id, &parameter_desc::id);
    if (i == t.parameters().end() || i->member != p.member ||
        !std::holds_alternative<caors::vec4>(i->initial))
      return false;
  }
  return true;
}
material_result<material_template> standard_surface::create(gpu::shader_program program) {
  const auto desc = description();
  auto result = material_template::create(
      std::move(program),
      {.family = desc.family, .parameters = desc.parameters, .alpha = desc.alpha});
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
  const auto desc = description();
  return material_template::create({.family = desc.family,
                                    .library = std::move(library),
                                    .shader = shader,
                                    .entry = entry,
                                    .parameters = desc.parameters,
                                    .alpha = desc.alpha});
}
} // namespace granit::rendering
