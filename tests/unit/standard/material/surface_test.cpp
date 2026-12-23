// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../support/shaders/library.h"
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstring>
#include <granit/rendering/material.h>
#include <granit/standard/material/surface.h>

namespace granit::rendering {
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
  auto schema = make().value();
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
  CHECK(make().error() == material_issue::incompatible);
  std::swap(fields[0].offset, fields[1].offset);
  fields[0].name = "extra";
  CHECK(make().failed());
  fields[0].name = "surface_factors";
  bindings[0].min_size = 64;
  CHECK(make().failed());
  CHECK(standard_surface::create({}, "f").failed());
}
} // namespace granit::rendering
