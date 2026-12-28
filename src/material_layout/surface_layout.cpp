// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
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
namespace {
struct uv_field {
  parameter_id id;
  std::string_view name;
};
constexpr uv_field uv_fields[] = {
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa20"), "base_color_uv_x"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa21"), "base_color_uv_y"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa22"), "metallic_roughness_uv_x"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa23"), "metallic_roughness_uv_y"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa24"), "normal_uv_x"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa25"), "normal_uv_y"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa26"), "occlusion_uv_x"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa27"), "occlusion_uv_y"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa28"), "emission_uv_x"},
    {parameter_id::literal("11a06555-0ee9-4bc8-94b9-a738c855aa29"), "emission_uv_y"},
};
}
caors::result<std::array<parameter_edit, 13>, material_issue>
standard_surface_layout::mapped_edits(forward_inputs inputs, const surface_values& values,
                                      const surface_uvs& uv) {
  if (inputs == forward_inputs::basic || uv.check(inputs) != forward_layout_issue::none)
    return caors::unexpected{material_issue::invalid_parameter};
  std::array<parameter_edit, 13> result{};
  std::ranges::copy(values.edits(), result.begin());
  unsigned i = 0;
  for (auto& v : uv.slots()) {
    float c = std::cos(v.rotation), s = std::sin(v.rotation);
    result[3 + i] = {uv_fields[i].id, caors::vec4{c * v.scale.x, -s * v.scale.y, v.offset.x,
                                                  v.set == surface_uv_set::uv1 ? 1.f : 0.f}};
    ++i;
    result[3 + i] = {uv_fields[i].id, caors::vec4{s * v.scale.x, c * v.scale.y, v.offset.y, 0}};
    ++i;
  }
  return result;
}
material_layout_desc standard_surface_layout::mapped_description() {
  static const auto fields = [] {
    std::array<parameter_desc, 13> parameters{};
    std::ranges::copy(description().parameters, parameters.begin());
    const auto defaults = mapped_edits(forward_inputs::mapped, {}, {}).value();
    for (unsigned i = 3; i < parameters.size(); ++i) {
      auto name = uv_fields[i - 3].name;
      parameters[i] = {defaults[i].id, name, name, *defaults[i].value};
    }
    return parameters;
  }();
  using enum gpu::binding_kind;
  static const resource_parameter_desc resources[] = {
      {base_color_map, "base_color_map", texture, {1}},
      {base_color_sampler, "base_color_sampler", sampler, {2}},
      {metallic_roughness_map, "metallic_roughness_map", texture, {3}},
      {metallic_roughness_sampler, "metallic_roughness_sampler", sampler, {4}},
      {normal_map, "normal_map", texture, {5}},
      {normal_sampler, "normal_sampler", sampler, {6}},
      {occlusion_map, "occlusion_map", texture, {7}},
      {occlusion_sampler, "occlusion_sampler", sampler, {8}},
      {emission_map, "emission_map", texture, {9}},
      {emission_sampler, "emission_sampler", sampler, {10}},
  };
  auto result = description();
  result.parameters = fields;
  result.group = 1;
  result.alpha->sampled = true;
  result.resources = resources;
  return result;
}

material_layout_desc standard_surface_layout::mapped_no_normal_description() {
  auto result = mapped_description();
  auto r = result.resources;
  static const resource_parameter_desc resources[] = {r[0], r[1], r[2], r[3],
                                                      r[6], r[7], r[8], r[9]};
  result.resources = resources;
  return result;
}

material_layout_desc standard_surface_layout::textured_description() {
  auto result = mapped_description();
  result.resources = result.resources.first(2);
  return result;
}

bool standard_surface_layout::matches_block(const gpu::reflected_entry& entry, std::uint32_t group,
                                            bool mapped) noexcept {
  const auto size = mapped ? mapped_byte_size : byte_size;
  if (entry.stage != gpu::shader_stage::fragment)
    return false;
  bool found = false;
  for (const auto& b : entry.bindings) {
    if (b.group != group || b.binding)
      continue;
    if (found || b.kind != gpu::binding_kind::uniform_buffer || b.min_size != size ||
        b.visibility != gpu::shader_stage::fragment)
      return false;
    found = true;
  }
  const auto fields = (mapped ? mapped_description() : description()).parameters;
  unsigned seen = 0;
  for (const auto& m : entry.members) {
    if (m.group != group || m.binding)
      continue;
    if (m.offset >= size || m.offset % 16 || m.size != 16 || m.alignment != 16 || m.count != 1 ||
        m.stride || m.matrix.dimension || !m.valid_type() ||
        (m.scalar != gpu::scalar_kind::unknown && m.scalar != gpu::scalar_kind::float32))
      return false;
    const auto index = static_cast<unsigned>(m.offset / 16);
    if (m.name != fields[index].member || (seen & (1u << index)))
      return false;
    seen |= 1u << index;
  }
  return found && seen == (1u << fields.size()) - 1;
}
caors::result<material_layout_desc, layout_error>
standard_surface_layout::map_description(gpu::shader_format target,
                                         const gpu::reflected_entry& entry) {
  std::size_t count = 0;
  for (const auto& b : entry.bindings) {
    if (!b.group)
      continue;
    if (b.group != 1 || b.visibility != gpu::shader_stage::fragment)
      return caors::unexpected{
          layout_error{material_issue::incompatible, target, b.group, b.binding}};
    ++count;
  }
  if (count == 1 + textured_description().resources.size())
    return textured_description();
  if (count == 1 + mapped_no_normal_description().resources.size())
    return mapped_no_normal_description();
  if (count == 1 + mapped_description().resources.size())
    return mapped_description();
  return caors::unexpected{layout_error{material_issue::incompatible, target, 1, 0}};
}

caors::result<material_layout, layout_error>
standard_surface_layout::resolve(gpu::shader_format target, const gpu::reflected_entry& entry) {
  if (matches_block(entry, 1, true)) {
    auto desc = map_description(target, entry);
    if (desc.failed())
      return caors::unexpected{desc.error()};
    return material_layout::resolve(target, entry, desc.value());
  }
  if (entry.bindings.size() != 1 || entry.members.size() != 3 || !matches_block(entry))
    return caors::unexpected{layout_error{material_issue::incompatible, target, 0, 0}};
  return material_layout::resolve(target, entry, description());
}
} // namespace granit::rendering
