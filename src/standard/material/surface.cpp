// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../formats/shader/standard_program.h"
#include "../../rendering/draw_access.h"
#include "../shader_programs.h"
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
namespace {
material_result<void> apply_maps(const gpu::device& d, material_instance& instance,
                                 const surface_maps& maps, std::span<const parameter_edit> edits,
                                 const surface_options* options = nullptr) {
  auto definition = instance.definition();
  if (definition.group_index() != 1 || !standard_surface::matches(definition))
    return caors::unexpected{material_issue::incompatible};
  const auto fields = standard_surface::mapped_description().resources;
  std::array<material_resources, 10> set{};
  std::array<parameter_id, 10> clear{};
  std::size_t i = 0, n = 0, c = 0;
  for (const auto& map :
       {maps.base_color, maps.metallic_roughness, maps.normal, maps.occlusion, maps.emission}) {
    auto texture = fields[i++].id;
    auto sampler = fields[i++].id;
    if (!definition.layout().resource(texture)) {
      if (map)
        return caors::unexpected{material_issue::incompatible};
      continue;
    }
    if (map) {
      set[n++] = {texture, map->view};
      set[n++] = {sampler, map->sampler};
    } else {
      clear[c++] = texture;
      clear[c++] = sampler;
    }
  }
  const auto resources = std::span(set).first(n);
  const auto clears = std::span(clear).first(c);
  if (options)
    return detail::draw_access::edit(instance, options->alpha, options->sidedness, edits, &d,
                                     resources, clears);
  return instance.edit(d, resources, edits, clears);
}
}
material_result<void> standard_surface::apply(const gpu::device& d, material_instance& instance,
                                              const surface_values& values,
                                              const surface_maps& maps) {
  return apply_maps(d, instance, maps, values.edits());
}
namespace {
material_result<void> apply_coordinates(const gpu::device& d, material_instance& instance,
                                        const surface_values& values, const surface_maps& maps,
                                        const surface_uvs& uv, const surface_options* options) {
  auto definition = instance.definition();
  if (definition.group_index() != 1)
    return caors::unexpected{material_issue::incompatible};
  const auto inputs = definition.layout().resource(standard_surface::normal_map)
                          ? forward_inputs::mapped
                      : definition.layout().resource(standard_surface::emission_map)
                          ? forward_inputs::mapped_no_normal
                          : forward_inputs::textured;
  auto edits = standard_surface::mapped_edits(inputs, values, uv);
  if (edits.failed())
    return caors::unexpected{edits.error()};
  return apply_maps(d, instance, maps, edits.value(), options);
}
}
material_result<void> standard_surface::apply(const gpu::device& d, material_instance& instance,
                                              const surface_values& values,
                                              const surface_maps& maps, const surface_uvs& uv) {
  return apply_coordinates(d, instance, values, maps, uv, nullptr);
}
material_result<void> standard_surface::apply_full(material_instance& instance,
                                                   const surface_values& values,
                                                   const surface_options& options) {
  if (instance.definition().group_index() != 0 || !matches(instance.definition()))
    return caors::unexpected{material_issue::incompatible};
  if (!options.valid_state() ||
      options.uv.check(forward_inputs::basic) != forward_layout_issue::none)
    return caors::unexpected{material_issue::invalid_parameter};
  return detail::draw_access::edit(instance, options.alpha, options.sidedness, values.edits());
}
material_result<void> standard_surface::apply_full(const gpu::device& d,
                                                   material_instance& instance,
                                                   const surface_values& values,
                                                   const surface_maps& maps,
                                                   const surface_options& options) {
  if (!options.valid_state())
    return caors::unexpected{material_issue::invalid_parameter};
  return apply_coordinates(d, instance, values, maps, options.uv, &options);
}

material_result<prepared_material> standard_surface::prepare(const gpu::device& d,
                                                             material_instance& instance,
                                                             surface_defaults defaults) {
  std::array<material_resources, 10> missing{};
  std::size_t n = 0;
  auto definition = instance.definition();
  if (definition.group_index() != 1 || !matches(definition))
    return caors::unexpected{material_issue::incompatible};
  for (auto& field : definition.resource_parameters()) {
    auto selected = instance.has_override(field.id);
    if (selected.failed())
      return caors::unexpected{material_issue::incompatible};
    if (selected.value())
      continue;
    if (field.kind == gpu::binding_kind::sampler)
      missing[n++] = {field.id, defaults.sampler};
    else
      missing[n++] = {field.id, field.id == normal_map ? defaults.flat_normal : defaults.white};
  }
  return instance.prepare(d, std::span(missing).first(n));
}

bool standard_surface::matches(const material_template& t) noexcept {
  auto* info = detail::draw_access::reflection(t);
  if (t.group_index() == 1) {
    if (!info || !matches_block(*info, 1, true))
      return false;
    auto resources =
        t.resource_parameters().size() == textured_description().resources.size()
            ? textured_description().resources
        : t.resource_parameters().size() == mapped_no_normal_description().resources.size()
            ? mapped_no_normal_description().resources
            : mapped_description().resources;
    if (t.resource_parameters().size() != resources.size())
      return false;
    for (const auto& expected : resources) {
      auto* r = t.layout().resource(expected.id);
      if (!r || r->kind != expected.kind || r->bindings != expected.bindings ||
          r->sampling != expected.sampling)
        return false;
    }
  } else if (!surface_layout(info))
    return false;
  for (auto& p : (t.group_index() == 1 ? mapped_description() : description()).parameters) {
    auto i = std::ranges::find(t.parameters(), p.id, &parameter_desc::id);
    if (i == t.parameters().end() || i->member != p.member ||
        !std::holds_alternative<caors::vec4>(i->initial))
      return false;
  }
  return true;
}
material_result<material_template> standard_surface::create(const gpu::shader_library& library,
                                                            forward_inputs inputs) {
  namespace standard = granit::detail::standard_program;
  // 只为材质取布局。绘制时仍按当前视图明确选择光照程序。
  unsigned maps = 0;
  switch (inputs) {
  case forward_inputs::basic:
    break;
  case forward_inputs::textured:
    maps = standard::base_color;
    break;
  case forward_inputs::mapped_no_normal:
  case forward_inputs::mapped:
    maps = standard::pbr;
    break;
  default:
    return caors::unexpected{material_issue::invalid_definition};
  }
  for (auto path :
       {standard::unlit, standard::forward, standard::combined, standard::ibl, standard::shadow}) {
    if ((path == standard::unlit) != (maps == 0))
      continue;
    for (auto pair : standard::programs) {
      if (pair.required != (path | maps) || pair.fragment.ends_with("_blend"))
        continue;
      if (pair.fragment.starts_with("uv_") != (inputs == forward_inputs::mapped_no_normal))
        continue;
      auto program =
          library.find_program(standard::shader, standard::name(pair.vertex, pair.fragment));
      if (!program)
        continue;
      auto result = create(std::move(program));
      if (result.failed())
        return result;
      auto expected = inputs == forward_inputs::basic              ? description()
                      : inputs == forward_inputs::textured         ? textured_description()
                      : inputs == forward_inputs::mapped_no_normal ? mapped_no_normal_description()
                                                                   : mapped_description();
      if (result.value().group_index() != expected.group ||
          result.value().resource_parameters().size() != expected.resources.size())
        return caors::unexpected{material_issue::incompatible};
      return result;
    }
  }
  return caors::unexpected{material_issue::invalid_definition};
}

material_result<material_template> standard_surface::create(gpu::shader_program program) {
  auto desc = description();
  if (program && program->fragment && !program->fragment->reflection.entries().empty()) {
    const auto& entry = program->fragment->reflection.entries().front();
    if (matches_block(entry, 1, true)) {
      auto maps = map_description(gpu::target_shader_format(), entry);
      if (maps.failed())
        return caors::unexpected{maps.error().issue};
      desc = maps.value();
    }
  }
  auto result = material_template::create(std::move(program), {.family = desc.family,
                                                               .parameters = desc.parameters,
                                                               .resources = desc.resources,
                                                               .alpha = desc.alpha,
                                                               .group = desc.group});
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
