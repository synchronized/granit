// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../support/shaders/library.h"
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstring>
#include <granit/rendering/material.h>
#include <granit/standard/material/surface.h>
#include <limits>

namespace granit::rendering {
// 空花括号仍应唯一匹配原有的逐槽坐标重载。
static_assert(requires(const gpu::device& device, material_instance& instance,
                       const surface_values& values, const surface_maps& maps) {
  standard_surface::apply(device, instance, values, maps, {});
});

TEST_CASE("最终用途与完整选项在离线预检时一致", "[standard_material]") {
  using enum forward_layout_issue;
  constexpr gpu::vertex_stream_layout streams[] = {{32}};
  constexpr gpu::vertex_attribute attrs[] = {{0, 0, 0, gpu::vertex_format::float3},
                                             {1, 0, 12, gpu::vertex_format::float3},
                                             {2, 0, 24, gpu::vertex_format::float2}};
  surface_options options{};
  auto validate = [&] {
    return check_forward_layout({streams, attrs}, forward_inputs::textured, {.base_color = true},
                                options);
  };
  CHECK(validate() == none);
  options.uv.base_color.set = surface_uv_set::uv1;
  CHECK(validate() == missing_uv1);
  options.uv.base_color.rotation = NAN;
  CHECK(validate() == invalid_transform);
  options.uv = {};
  options.alpha = static_cast<alpha_mode>(12);
  CHECK(validate() == invalid_options);
  options.alpha = alpha_mode::opaque;
  CHECK(check_forward_layout({streams, attrs}, forward_inputs::basic, {.normal = true}, options) ==
        incompatible_usage);
}

TEST_CASE("完整纯色更新只提交一次，失败与重复覆盖不改变修订", "[standard_material]") {
  auto schema = standard_surface::create(portable::standard(), forward_inputs::basic).value();
  material_instance instance(schema);
  const auto initial = instance.revision();
  surface_options options{alpha_mode::mask, surface_sidedness::double_sided};
  auto apply = [&](surface_values values = {}) {
    return standard_surface::apply_full(instance, values, options);
  };
  REQUIRE(apply().ok());
  CHECK(instance.revision() == initial + 1);
  REQUIRE(apply().ok());
  CHECK(instance.revision() == initial + 1);
  options.alpha = alpha_mode::blend;
  REQUIRE(apply().ok());
  CHECK(instance.revision() == initial + 2);
  options.sidedness = surface_sidedness::single_sided;
  CHECK(apply({.metallic = NAN}).failed());
  options.uv.base_color.set = surface_uv_set::uv1;
  CHECK(apply().failed());
  options.uv = {};
  options.sidedness = static_cast<surface_sidedness>(99);
  CHECK(apply().failed());
  options.sidedness = surface_sidedness::double_sided;
  REQUIRE(apply().ok());
  CHECK(instance.revision() == initial + 2);
  material_instance mapped(
      standard_surface::create(portable::standard(), forward_inputs::mapped).value());
  CHECK(standard_surface::apply_full(mapped, {}, options).failed());
}

TEST_CASE("逐槽坐标在离线与运行时保持相同的变换顺序", "[standard_material]") {
  using enum forward_layout_issue;
  constexpr auto inputs = forward_inputs::mapped;
  auto schema = standard_surface::create(portable::standard(), inputs).value();
  material_instance instance(schema);
  surface_uvs uv{};
  uv.emission = {
      .set = surface_uv_set::uv1, .offset = {.25f, .5f}, .scale = {2, 3}, .rotation = 1.57079633f};
  auto edits = standard_surface::mapped_edits(inputs, {}, uv);
  REQUIRE(edits.ok());
  auto offline = schema.layout().pack(edits.value()).value();
  REQUIRE(instance.edit(edits.value()).ok());
  auto packed = instance.pack().value();
  std::array<float, 52> data{};
  REQUIRE(packed.view().size() == sizeof(data));
  REQUIRE(offline.size() == sizeof(data));
  CHECK(std::memcmp(offline.data(), packed.view().data(), sizeof(data)) == 0);
  std::memcpy(data.data(), packed.view().data(), sizeof(data));
  for (unsigned i = 12; i < 44; i += 8) {
    CHECK(data[i] == 1);
    CHECK(data[i + 3] == 0);
    CHECK(data[i + 5] == 1);
  }
  CHECK(std::abs(data[44]) < 1e-5f);
  CHECK(std::abs(data[45] + 3) < 1e-5f);
  CHECK(data[46] == .25f);
  CHECK(data[47] == 1);
  CHECK(std::abs(data[48] - 2) < 1e-5f);
  CHECK(std::abs(data[49]) < 1e-5f);
  CHECK(data[50] == .5f);
  CHECK(uv.check(forward_inputs::textured) == invalid_transform);
  uv.normal.set = surface_uv_set::uv1;
  CHECK(uv.check(inputs) == unsupported_normal_uv);
  uv.normal = {.scale = {-1, 1}};
  CHECK(uv.check(inputs) == unsupported_normal_uv);
  uv.normal = {.rotation = .5f};
  CHECK(uv.check(inputs) == unsupported_normal_uv);
  uv.normal = {};
  uv.occlusion.offset.x = std::numeric_limits<float>::infinity();
  CHECK(standard_surface::mapped_edits(inputs, {}, uv).failed());
  uv.occlusion = {.set = static_cast<surface_uv_set>(99)};
  CHECK(uv.check(inputs) == invalid_transform);
}

TEST_CASE("标准布局仅对贴图模板推迟遮罩判定", "[standard_material]") {
  using layout = standard_surface_layout;
  REQUIRE(layout::description().alpha);
  CHECK_FALSE(layout::description().alpha->sampled);
  for (auto desc : {layout::textured_description(), layout::mapped_description(),
                    layout::mapped_no_normal_description()}) {
    REQUIRE(desc.alpha);
    CHECK(desc.alpha->sampled);
    CHECK(desc.alpha->opacity == layout::base_color);
    CHECK(desc.alpha->cutoff == layout::surface_factors);
  }
}

TEST_CASE("从归档按几何输入选择标准模板，不依赖固定光照名称", "[standard_material]") {
  const auto& library = portable::standard();
  for (auto inputs : {forward_inputs::basic, forward_inputs::textured,
                      forward_inputs::mapped_no_normal, forward_inputs::mapped}) {
    auto result = standard_surface::create(library, inputs);
    REQUIRE(result.ok());
    CHECK(standard_surface::matches(result.value()));
    CHECK(result.value().resource_parameters().size() ==
          (inputs == forward_inputs::basic              ? 0u
           : inputs == forward_inputs::textured         ? 2u
           : inputs == forward_inputs::mapped_no_normal ? 8u
                                                        : 10u));
    CHECK(standard_surface::create(gpu::shader_library{}, inputs).failed());
  }
}

TEST_CASE("按最终贴图组合选择布局，未驻留时不需要设备", "[standard_material]") {
  for (unsigned mask = 0; mask < 32; ++mask) {
    CAPTURE(mask);
    surface_maps maps;
    auto slot = [&](unsigned bit) -> std::optional<surface_map> {
      if (mask & bit)
        return surface_map{};
      return {};
    };
    maps = {slot(1), slot(2), slot(4), slot(8), slot(16)};
    auto selected = standard_surface::select_inputs(maps);
    CHECK(selected == ((mask & 4) ? forward_inputs::mapped
                       : mask > 1 ? forward_inputs::mapped_no_normal
                       : mask     ? forward_inputs::textured
                                  : forward_inputs::basic));
  }
  auto program = portable::standard().find_program("standard", "textured_mesh_uv_ibl");
  REQUIRE(program);
  auto layout = standard_surface::resolve(gpu::target_shader_format(),
                                          program->fragment->reflection.entries().front());
  REQUIRE(layout.ok());
  CHECK_FALSE(layout.value().resource(standard_surface::normal_map));
  REQUIRE(layout.value().resource(standard_surface::occlusion_map));
  CHECK(layout.value().resource(standard_surface::occlusion_map)->bindings.front() == 7);
}

TEST_CASE("基色贴图仅绑定一对纹理与采样器，离线与运行时校验一致", "[standard_material]") {
  using surface = standard_surface;
  auto program = portable::standard().find_program("standard", "textured_mesh_textured_ibl");
  REQUIRE(program);
  auto entry = program->fragment->reflection.entries().front();
  auto layout = surface::resolve(gpu::target_shader_format(), entry);
  REQUIRE(layout.ok());
  auto schema = surface::create(program).value();
  CHECK(surface::matches(schema));
  CHECK(schema.resource_parameters().size() == 2);
  CHECK(layout.value().compare(schema.layout()).bindings);
  CHECK(layout.value().resource(surface::base_color_map)->bindings.front() == 1);
  CHECK(layout.value().resource(surface::base_color_sampler)->bindings.front() == 2);
  CHECK_FALSE(layout.value().resource(surface::normal_map));
  caors::vector<gpu::shader_binding> bindings(entry.bindings.begin(), entry.bindings.end());
  entry.bindings = bindings;
  for (auto& slot : bindings)
    if (slot.group == 1 && slot.binding == 2) {
      slot.group = 2;
      CHECK(surface::resolve(gpu::target_shader_format(), entry).failed());
      slot.group = 1;
      slot.kind = gpu::binding_kind::texture;
    }
  CHECK(surface::resolve(gpu::target_shader_format(), entry).failed());
}

TEST_CASE("标准贴图模板共享离线布局并拒绝错误采样类型", "[standard_material]") {
  using surface = standard_surface;
  auto program = portable::standard().find_program("standard", "mapped_mesh_mapped_ibl");
  REQUIRE(program);
  auto entry = program->fragment->reflection.entries().front();
  auto layout = surface::resolve(gpu::target_shader_format(), entry);
  REQUIRE(layout.ok());
  auto schema = surface::create(program).value();
  CHECK(surface::matches(schema));
  CHECK(schema.group_index() == 1);
  CHECK(schema.resource_parameters().size() == 10);
  CHECK(layout.value().compare(schema.layout()).bindings);
  CHECK(layout.value().resource(surface::normal_map)->bindings.front() == 5);
  CHECK(layout.value().resource(surface::emission_sampler)->bindings.front() == 10);
  caors::vector<gpu::shader_binding> bindings(entry.bindings.begin(), entry.bindings.end());
  entry.bindings = bindings;
  for (auto& slot : bindings)
    if (slot.group == 1 && slot.binding == 5)
      slot.sampling.dimension = gpu::view_dimension::cube;
  CHECK(surface::resolve(gpu::target_shader_format(), entry).failed());
}

TEST_CASE("标准材质按逻辑名称识别并拒绝物理错位", "[standard_material]") {
  constexpr auto stage = gpu::shader_stage::fragment;
  gpu::shader_binding bindings[] = {{0, 0, gpu::binding_kind::uniform_buffer, stage, 48}};
  gpu::shader_member fields[] = {{"surface_factors", 0, 0, 32, 16, 16},
                                 {"base_color", 0, 0, 0, 16, 16},
                                 {"emission_metallic", 0, 0, 16, 16, 16}};
  auto make = [&] {
    gpu::reflected_entry entries[] = {{"main", stage, bindings, fields}};
    auto info = gpu::shader_reflection::create(entries).value();
    gpu::shader_artifact artifacts[] = {{"f", portable::artifact("custom").code, info}};
    return standard_surface::create(gpu::shader_library::load(artifacts).value(), "f");
  };
  using contract = standard_surface_layout;
  gpu::reflected_entry entry{"main", stage, bindings, fields};
  using enum gpu::shader_format;
  CHECK(contract::resolve(spirv, entry).error().issue == material_issue::missing_type);
  auto schema = make().value();
  for (auto& field : fields) {
    field.scalar = gpu::scalar_kind::float32;
    field.lanes = 4;
  }
  auto offline = contract::resolve(spirv, entry).value();
  auto web = contract::resolve(wgsl, entry).value();
  CHECK(offline.compare(web).bytes);
  CHECK(offline.compare(web).bindings);
  CHECK(offline.field(contract::emission_metallic)->offset == 16);
  CHECK(offline.field(contract::surface_factors)->offset == 32);
  fields[1].scalar = gpu::scalar_kind::uint32;
  CHECK(contract::resolve(wgsl, entry).failed());
  CHECK(make().failed());
  fields[1].scalar = gpu::scalar_kind::float32;
  bindings[0].binding = 1;
  CHECK_FALSE(contract::matches_block(entry));
  bindings[0].binding = 0;
  // Forward 只移动物理组号，独立模板的组零约束仍然有效。
  bindings[0].group = 1;
  CHECK_FALSE(contract::matches_block(entry, 1));
  for (auto& field : fields)
    field.group = 1;
  CHECK(contract::matches_block(entry, 1));
  CHECK_FALSE(contract::matches_block(entry));
  CHECK(contract::resolve(wgsl, entry).failed());
  bindings[0].group = 0;
  for (auto& field : fields)
    field.group = 0;
  CHECK(standard_surface::matches(schema));
  material_instance instance(schema);
  auto packed = instance.pack().value();
  std::array<float, 12> expected = {1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 0.5f};
  REQUIRE(packed.view().size() == sizeof(expected));
  CHECK(std::memcmp(packed.view().data(), expected.data(), sizeof(expected)) == 0);
  auto revision = instance.revision();
  surface_values values{.base_color = {.1f, .2f, .3f, .4f},
                        .emission = {1, 2, 3},
                        .metallic = .5f,
                        .roughness = .6f,
                        .occlusion = .7f,
                        .normal_scale = .8f,
                        .alpha_cutoff = .9f};
  REQUIRE(standard_surface::apply(instance, values).ok());
  CHECK(instance.revision() == revision + 1);
  auto cooked = offline.pack(values.edits()).value();
  REQUIRE(cooked.size() == sizeof(expected));
  CHECK(std::memcmp(cooked.data(), instance.pack().value().view().data(), cooked.size()) == 0);
  expected = {.1f, .2f, .3f, .4f, 1, 2, 3, .5f, .6f, .7f, .8f, .9f};
  CHECK(std::memcmp(instance.pack().value().view().data(), expected.data(), sizeof(expected)) == 0);
  REQUIRE(standard_surface::apply(instance, values).ok());
  CHECK(instance.revision() == revision + 1);
  values.metallic = 0;
  values.alpha_cutoff = NAN;
  CHECK(standard_surface::apply(instance, values).failed());
  CHECK(instance.revision() == revision + 1);
  CHECK(std::memcmp(instance.pack().value().view().data(), expected.data(), sizeof(expected)) == 0);
  REQUIRE(standard_surface::apply(instance, {}).ok());
  CHECK(std::memcmp(instance.pack().value().view().data(), packed.view().data(),
                    sizeof(expected)) == 0);
  std::swap(fields[0].offset, fields[1].offset);
  CHECK(contract::resolve(spirv, entry).error().issue == material_issue::incompatible);
  CHECK(make().error() == material_issue::incompatible);
  std::swap(fields[0].offset, fields[1].offset);
  fields[0].name = "extra";
  CHECK(make().failed());
  fields[0].name = "surface_factors";
  bindings[0].min_size = 64;
  CHECK(make().failed());
  CHECK(standard_surface::create({}, "f").failed());
  CHECK(offline.pack(values.edits()).failed());
  CHECK(offline.pack().value() == web.pack().value());
}
} // namespace granit::rendering
