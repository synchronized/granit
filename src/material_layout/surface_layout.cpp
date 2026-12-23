// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/standard/material/surface_layout.h>

namespace granit::rendering {
std::array<parameter_edit, 3> surface_values::edits() const {
  using layout = standard_surface_layout;
  return {
      {{layout::base_color, base_color},
       {layout::emission_metallic, caors::vec4{emission.x, emission.y, emission.z, metallic}},
       {layout::surface_factors, caors::vec4{roughness, occlusion, normal_scale, alpha_cutoff}}}};
}
material_layout_desc standard_surface_layout::description() noexcept {
  static const auto fields = [] {
    const auto defaults = surface_values{}.edits();
    constexpr std::string_view names[] = {"base_color", "emission_metallic", "surface_factors"};
    std::array<parameter_desc, 3> parameters{};
    for (std::size_t i = 0; i < parameters.size(); ++i)
      parameters[i] = {defaults[i].id, names[i], names[i], *defaults[i].value};
    return parameters;
  }();
  return {.family = "granit.standard_surface",
          .parameters = fields,
          .alpha = alpha_parameters{base_color, surface_factors}};
}
bool standard_surface_layout::matches_block(const gpu::reflected_entry& entry,
                                            std::uint32_t group) noexcept {
  if (entry.stage != gpu::shader_stage::fragment)
    return false;
  bool found = false;
  for (const auto& b : entry.bindings) {
    if (b.group != group || b.binding)
      continue;
    if (found || b.kind != gpu::binding_kind::uniform_buffer || b.min_size != byte_size ||
        b.visibility != gpu::shader_stage::fragment)
      return false;
    found = true;
  }
  const auto fields = description().parameters;
  unsigned seen = 0;
  for (const auto& m : entry.members) {
    if (m.group != group || m.binding)
      continue;
    if (m.offset >= byte_size || m.offset % 16 || m.size != 16 || m.alignment != 16 ||
        m.count != 1 || m.stride || m.matrix.dimension || !m.valid_type() ||
        (m.scalar != gpu::scalar_kind::unknown && m.scalar != gpu::scalar_kind::float32))
      return false;
    const auto index = static_cast<unsigned>(m.offset / 16);
    if (m.name != fields[index].member || (seen & (1u << index)))
      return false;
    seen |= 1u << index;
  }
  return found && seen == 7;
}
caors::result<material_layout, layout_error>
standard_surface_layout::resolve(gpu::shader_format target, const gpu::reflected_entry& entry) {
  if (entry.bindings.size() != 1 || entry.members.size() != 3 || !matches_block(entry))
    return caors::unexpected{layout_error{material_issue::incompatible, target, 0, 0}};
  return material_layout::resolve(target, entry, description());
}
} // namespace granit::rendering
