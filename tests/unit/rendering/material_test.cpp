// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../support/shaders/library.h"
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstring>
#include <granit/rendering/material.h>
#include <memory_resource>

namespace granit::rendering {
namespace {
TEST_CASE("离线布局区分值、字节和采样槽的兼容性，释放输入后可按 GUID 打包",
          "[rendering_material]") {
  const auto id = caors::guid::from_bytes({1}), image = caors::guid::from_bytes({2});
  auto resolve = [&](gpu::shader_format target, unsigned offset, unsigned slot,
                     gpu::scalar_kind scalar = gpu::scalar_kind::float32) {
    std::string name = offset ? "moved" : "gain";
    gpu::shader_binding bindings[] = {
        {2, 0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment, 16},
        {2,
         slot,
         gpu::binding_kind::texture,
         gpu::shader_stage::fragment,
         0,
         {gpu::view_dimension::cube}}};
    gpu::shader_member field{
        name, 2, 0, offset, 4, 4, 0, 1, {}, scalar, scalar == gpu::scalar_kind::unknown ? 0u : 1u};
    parameter_desc p{id, name, name, 0.5f};
    resource_parameter_desc r{
        image, "sky", gpu::binding_kind::texture, {slot}, {gpu::view_dimension::cube}};
    return material_layout::resolve(target,
                                    {"fs", gpu::shader_stage::fragment, bindings, {&field, 1}},
                                    {"surface", {&p, 1}, {&r, 1}, {}, 2, 0});
  };
  auto a = resolve(gpu::shader_format::spirv, 0, 1).value();
  auto b = resolve(gpu::shader_format::wgsl, 4, 1).value();
  auto c = resolve(gpu::shader_format::wgsl, 0, 2).value();
  REQUIRE(a.field(id));
  CHECK(a.field(id)->name == "gain");
  CHECK(a.resource(image)->bindings[0] == 1);
  CHECK_FALSE(a.resource(id));
  CHECK_FALSE(a.field(image));
  CHECK(a.compare(b).values);
  CHECK_FALSE(a.compare(b).bytes);
  CHECK(a.compare(b).bindings);
  CHECK(a.compare(c).bytes);
  CHECK_FALSE(a.compare(c).bindings);
  parameter_edit edits[] = {{id, 2.0f}, {id, 3.0f}};
  CHECK(b.pack(edits).failed());
  auto packed = b.pack({edits, 1}).value();
  std::array<float, 4> expected{0, 2, 0, 0};
  CHECK(std::ranges::equal(packed, std::as_bytes(std::span(expected))));
  edits[0].value = 1u;
  CHECK(b.pack({edits, 1}).failed());
  auto mismatch = resolve(gpu::shader_format::spirv, 0, 1, gpu::scalar_kind::uint32);
  REQUIRE(mismatch.failed());
  CHECK(mismatch.error().id == id);
  CHECK(mismatch.error().field == "gain");
  CHECK(mismatch.error().issue == material_issue::incompatible);
  auto legacy = resolve(gpu::shader_format::wgsl, 0, 1, gpu::scalar_kind::unknown);
  REQUIRE(legacy.failed());
  CHECK(legacy.error().issue == material_issue::missing_type);
  CHECK(resolve(gpu::shader_format::spirv, 16, 1).failed());
  CHECK(resolve(gpu::shader_format::invalid, 0, 1).failed());
}

// 单元测试构造不同布局的反射样本，只用于 CPU 打包，不交给驱动。
gpu::shader_library fixture(std::uint64_t offset = 16) {
  gpu::shader_binding bindings[] = {
      {0, 0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment, 48}};
  gpu::shader_member fields[] = {{"color", 0, 0, offset, 16, 16}, {"factor", 0, 0, 0, 4, 4}};
  gpu::reflected_entry entries[] = {{"main", gpu::shader_stage::fragment, bindings, fields}};
  auto info = gpu::shader_reflection::create(entries).value();
  gpu::shader_artifact artifacts[] = {
      {"f", portable::artifact("sample", granit::gpu::shader_format::wgsl).code, info},
      {"f", portable::artifact("sample", granit::gpu::shader_format::spirv).code, info}};
  return gpu::shader_library::load(artifacts).value();
}
}
TEST_CASE("无设备数值批量编辑按覆盖意图提交，失败不改变任何字段", "[rendering_material]") {
  parameter_desc fields[] = {{caors::guid::from_bytes({3}), "color", "color", caors::vec4{}},
                             {caors::guid::from_bytes({4}), "factor", "factor", 0.5f}};
  material_instance instance(material_template::create({.family = "surface",
                                                        .library = fixture(),
                                                        .shader = "f",
                                                        .entry = "main",
                                                        .binding = 0,
                                                        .parameters = fields})
                                 .value());
  auto revision = instance.revision();
  CHECK(instance.edit({}).ok());
  CHECK(instance.revision() == revision);
  parameter_edit batch[] = {{caors::guid::from_bytes({4}), 0.5f},
                            {caors::guid::from_bytes({3}), caors::vec4{1}}};
  REQUIRE(instance.edit(batch).ok());
  CHECK(instance.has_override(caors::guid::from_bytes({4})).value());
  ++revision;
  CHECK(instance.revision() == revision);
  CHECK(instance.edit(batch).ok());
  CHECK(instance.set(caors::guid::from_bytes({3}), caors::vec4{1}).ok());
  CHECK(instance.revision() == revision);

  batch[0].value.reset();
  for (auto bad : {parameter_edit{caors::guid::from_bytes({4}), 0.f},
                   parameter_edit{caors::guid::from_bytes({99}), 0.f},
                   parameter_edit{caors::guid::from_bytes({3}), 1u},
                   parameter_edit{caors::guid::from_bytes({3}), caors::vec4{NAN}}}) {
    batch[1] = bad;
    REQUIRE(instance.edit(batch).error() == material_issue::invalid_parameter);
    CHECK(instance.revision() == revision);
    CHECK(instance.has_override(caors::guid::from_bytes({4})).value());
    CHECK(std::get<caors::vec4>(instance.get(caors::guid::from_bytes({3})).value()) ==
          caors::vec4{1});
  }
  batch[1] = {caors::guid::from_bytes({3}), caors::vec4{2}};
  REQUIRE(instance.edit(batch).ok());
  CHECK(instance.revision() == revision + 1);
  CHECK_FALSE(instance.has_override(caors::guid::from_bytes({4})).value());
  CHECK(std::get<float>(instance.get(caors::guid::from_bytes({4})).value()) == 0.5f);
  CHECK(std::get<caors::vec4>(instance.get(caors::guid::from_bytes({3})).value()) ==
        caors::vec4{2});
}

TEST_CASE("材质仅映射指定组，同名成员和同号资源不能跨组补足", "[rendering_material]") {
  constexpr auto fs = gpu::shader_stage::fragment;
  using kind = gpu::binding_kind;
  gpu::shader_binding slots[] = {{1, 0, kind::uniform_buffer, fs, 16},
                                 {1, 1, kind::texture, fs},
                                 {2, 0, kind::uniform_buffer, fs, 32},
                                 {2, 1, kind::sampler, fs}};
  gpu::shader_member members[] = {{"color", 1, 0, 0, 16, 16}, {"color", 2, 0, 16, 16, 16}};
  gpu::reflected_entry entries[] = {{"main", fs, slots, members}};
  auto info = gpu::shader_reflection::create(entries).value();
  gpu::shader_artifact code[] = {
      {"f", portable::artifact("sample", granit::gpu::shader_format::wgsl).code, info},
      {"f", portable::artifact("sample", granit::gpu::shader_format::spirv).code, info}};
  auto library = gpu::shader_library::load(code).value();
  parameter_desc values[] = {
      {caors::guid::from_bytes({1}), "color", "color", caors::vec4{1, 0, 0, 1}}};
  resource_parameter_desc resources[] = {
      {caors::guid::from_bytes({2}), "filter", kind::sampler, {1}}};
  auto create = [&](std::uint32_t group) {
    return material_template::create({.family = "leaf",
                                      .library = library,
                                      .shader = "f",
                                      .entry = "main",
                                      .binding = 0,
                                      .parameters = values,
                                      .resources = resources,
                                      .alpha = {},
                                      .group = group});
  };
  CHECK(create(0).failed());
  CHECK(create(1).failed());
  auto t = create(2).value();
  CHECK(t.group_index() == 2);
  CHECK(t.find_parameter("color").value() == caors::guid::from_bytes({1}));
  CHECK(t.find_parameter("filter").value() == caors::guid::from_bytes({2}));
  CHECK(t.find_parameter("Filter").error() == material_issue::invalid_parameter);
  CHECK(t.find_parameter("").failed());
  auto bytes = material_instance(t).pack().value();
  REQUIRE(bytes.view().size() == 32);
  float red{};
  std::memcpy(&red, bytes.view().data() + 16, 4);
  CHECK(red == 1.f);
  resources[0].kind = kind::texture;
  CHECK(create(2).failed());
  CHECK(create(1).ok());
}

TEST_CASE("Caors 向量按反射偏移写入，紧凑 vec3 不改变 Uniform 对齐", "[rendering_material]") {
  constexpr auto stage = gpu::shader_stage::fragment;
  gpu::shader_binding bindings[] = {{0, 0, gpu::binding_kind::uniform_buffer, stage, 48}};
  gpu::shader_member members[] = {
      {"uv", 0, 0, 0, 8, 8}, {"normal", 0, 0, 16, 12, 16}, {"color", 0, 0, 32, 16, 16}};
  gpu::reflected_entry entries[] = {{"main", stage, bindings, members}};
  parameter_desc fields[] = {{caors::guid::from_bytes({1}), "uv", "uv", caors::vec2{}},
                             {caors::guid::from_bytes({2}), "normal", "normal", caors::vec3{}},
                             {caors::guid::from_bytes({3}), "color", "color", caors::vec4{1}}};
  auto make = [&] {
    auto info = gpu::shader_reflection::create(entries).value();
    gpu::shader_artifact artifacts[] = {
        {"f", portable::artifact("sample", granit::gpu::shader_format::wgsl).code, info},
        {"f", portable::artifact("sample", granit::gpu::shader_format::spirv).code, info}};
    return material_template::create({.family = "surface",
                                      .library = gpu::shader_library::load(artifacts).value(),
                                      .shader = "f",
                                      .entry = "main",
                                      .binding = 0,
                                      .parameters = fields});
  };
  material_instance instance(make().value());
  REQUIRE(instance.set(caors::guid::from_bytes({1}), caors::vec2{1, 2} * 2.f).ok());
  REQUIRE(instance.set(caors::guid::from_bytes({2}), caors::vec3{3, 4, 5}).ok());
  CHECK(std::get<caors::vec2>(instance.get(caors::guid::from_bytes({1})).value()).y == 4.f);
  auto revision = instance.revision();
  CHECK(instance.set(caors::guid::from_bytes({1}), caors::vec2{0, NAN}).failed());
  CHECK(instance.set(caors::guid::from_bytes({2}), caors::vec3{0, 0, INFINITY}).failed());
  CHECK(instance.set(caors::guid::from_bytes({2}), caors::vec2{}).failed());
  CHECK(instance.revision() == revision);
  auto packed = instance.pack().value();
  constexpr float expected[] = {2, 4, 0, 0, 3, 4, 5, 0, 1, 1, 1, 1};
  REQUIRE(packed.view().size() == sizeof(expected));
  CHECK(std::memcmp(packed.view().data(), expected, sizeof(expected)) == 0);
  members[1].alignment = 4;
  members[1].offset = 8;
  CHECK(make().failed());
}

TEST_CASE("资源参数映射验证命名、类型和完整覆盖，允许一源多槽", "[rendering_material]") {
  using kind = gpu::binding_kind;
  constexpr auto stage = gpu::shader_stage::fragment;
  gpu::shader_binding bindings[] = {{0, 0, kind::uniform_buffer, stage, 16},
                                    {0, 1, kind::texture, stage},
                                    {0, 2, kind::sampler, stage},
                                    {0, 3, kind::texture, stage}};
  gpu::shader_member members[] = {{"tint", 0, 0, 0, 16, 16}};
  gpu::reflected_entry entries[] = {{"main", stage, bindings, members}};
  auto reflection = gpu::shader_reflection::create(entries).value();
  gpu::shader_artifact artifacts[] = {
      {"f", portable::artifact("sample", granit::gpu::shader_format::wgsl).code, reflection},
      {"f", portable::artifact("sample", granit::gpu::shader_format::spirv).code, reflection}};
  auto library = gpu::shader_library::load(artifacts).value();
  parameter_desc fields[] = {{caors::guid::from_bytes({1}), "color", "tint", caors::vec4{}}};
  std::string name = "diffuse";
  resource_parameter_desc resources[] = {
      {caors::guid::from_bytes({101}), name, kind::texture, {1, 3}},
      {caors::guid::from_bytes({202}), "filter", kind::sampler, {2}}};
  auto create = [&] {
    return material_template::create({.family = "surface",
                                      .library = library,
                                      .shader = "f",
                                      .entry = "main",
                                      .binding = 0,
                                      .parameters = fields,
                                      .resources = resources});
  };
  resources[0].sampling.dimension = gpu::view_dimension::cube;
  CHECK(create().failed());
  resources[0].sampling = {};
  resources[1].sampling.sampler = gpu::sampler_kind::comparison;
  CHECK(create().failed());
  resources[1].sampling = {};
  auto valid = create().value();
  name.front() = 'D';
  resources[0].bindings.clear();
  CHECK(valid.resource_parameters()[0].name == "diffuse");
  CHECK(valid.resource_parameters()[0].bindings == caors::vector<std::uint32_t>{1, 3});
  CHECK(create().failed());
  for (auto slot : {0u, 1u, 2u, 99u}) {
    resources[0].bindings = {1, slot};
    CHECK(create().failed());
  }
  resources[0].bindings = {1};
  CHECK(create().failed());
  resources[0].bindings = {1, 3};
  for (auto id : {0u, 1u, 202u}) {
    resources[0].id = caors::guid::from_bytes({static_cast<std::uint8_t>(id)});
    CHECK(create().failed());
  }
  resources[0].id = caors::guid::from_bytes({101});
  for (auto alias : {"", "filter", "color"}) {
    resources[0].name = alias;
    CHECK(create().failed());
  }
  CHECK(material_template::create({.family = "surface",
                                   .library = library,
                                   .shader = "f",
                                   .entry = "main",
                                   .binding = 0,
                                   .parameters = fields})
            .failed());
}

TEST_CASE("多用途布局读取主模板的参数子集、默认值和覆盖", "[rendering_material]") {
  parameter_desc fields[] = {
      {caors::guid::from_bytes({3}), "color", "color", caors::vec4{1, 0, 0, 1}},
      {caors::guid::from_bytes({4}), "cutoff", "factor", 0.5f}};
  auto main = material_template::create({.family = "leaf",
                                         .library = fixture(),
                                         .shader = "f",
                                         .entry = "main",
                                         .binding = 0,
                                         .parameters = fields})
                  .value();
  gpu::shader_binding slots[] = {
      {0, 2, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment, 16}};
  gpu::shader_member members[] = {{"limit", 0, 2, 8, 4, 4}};
  gpu::reflected_entry entries[] = {{"main", gpu::shader_stage::fragment, slots, members}};
  auto info = gpu::shader_reflection::create(entries).value();
  gpu::shader_artifact code[] = {
      {"depth", portable::artifact("sample", granit::gpu::shader_format::wgsl).code, info},
      {"depth", portable::artifact("sample", granit::gpu::shader_format::spirv).code, info}};
  auto library = gpu::shader_library::load(code).value();
  parameter_desc subset[] = {{caors::guid::from_bytes({4}), "threshold", "limit", 0.1f}};
  auto make = [&](std::string_view family) {
    return material_template::create({.family = family,
                                      .library = library,
                                      .shader = "depth",
                                      .entry = "main",
                                      .binding = 2,
                                      .parameters = subset})
        .value();
  };
  auto depth = make("leaf");
  CHECK(main.with_program("", depth).failed());
  CHECK(main.with_program("depth", make("other")).failed());
  subset[0].id = caors::guid::from_bytes({3});
  CHECK(main.with_program("depth", make("leaf")).failed());
  subset[0].id = caors::guid::from_bytes({99});
  CHECK(main.with_program("depth", make("leaf")).failed());
  std::string name = "depth";
  auto combined = main.with_program(name, depth).value();
  name.clear();
  CHECK(combined.with_program("depth", depth).failed());
  CHECK(main.with_program("nested", combined).failed());
  material_instance leaf(combined.with_program("shadow", depth).value());
  CHECK(leaf.pack("missing").failed());
  CHECK(material_instance(main).pack("depth").failed());
  auto check = [&](float expected) {
    for (auto usage : {"depth", "shadow"}) {
      auto bytes = leaf.pack(usage).value();
      REQUIRE(bytes.view().size() == 16);
      float actual{};
      std::memcpy(&actual, bytes.view().data() + 8, sizeof actual);
      CHECK(actual == expected);
    }
  };
  check(0.5f);
  REQUIRE(leaf.set(caors::guid::from_bytes({4}), 0.8f).ok());
  check(0.8f);
  REQUIRE(leaf.clear_override(caors::guid::from_bytes({4})).ok());
  check(0.5f);
}

TEST_CASE("材质模板复制参数并校验逻辑类型、目标入口与布局", "[rendering_material]") {
  auto library = fixture();
  std::string name = "color";
  parameter_desc fields[] = {{caors::guid::from_bytes({3}), name, "color", caors::vec4{0, 0, 0, 1}},
                             {caors::guid::from_bytes({4}), "factor", "factor", 0.5f}};
  auto create = [&] {
    return material_template::create({.family = "surface",
                                      .library = library,
                                      .shader = "f",
                                      .entry = "main",
                                      .binding = 0,
                                      .parameters = fields});
  };
  auto schema = create().value();
  name[0] = 'C';
  CHECK(schema.parameters()[0].name == "color");
  CHECK(material_template::create({.family = "surface",
                                   .library = library,
                                   .shader = "f",
                                   .entry = "other",
                                   .binding = 0,
                                   .parameters = fields})
            .failed());
  CHECK(material_template::create({.family = "surface",
                                   .library = library,
                                   .shader = "f",
                                   .entry = "main",
                                   .binding = 1,
                                   .parameters = fields})
            .failed());
  fields[1].id = caors::guid::from_bytes({3});
  CHECK(create().failed());
  fields[1].id = caors::guid::from_bytes({4});
  fields[1].initial = caors::vec4{};
  CHECK(create().failed());
  fields[1].initial = INFINITY;
  CHECK(create().failed());
  material_instance instance(schema);
  CHECK(instance.get(parameter_id{}).failed());
  CHECK(instance.set(caors::guid::from_bytes({4}), 2u).failed());
  CHECK(instance.set(caors::guid::from_bytes({4}), NAN).failed());
  CHECK(instance.set(caors::guid::from_bytes({3}), caors::vec4{0, INFINITY, 1, 1}).failed());
  CHECK(instance.revision() == 1);
  auto original = instance.pack().value();
  CHECK(instance.set(caors::guid::from_bytes({4}), 0.25f).ok());
  auto packed = instance.pack().value();
  REQUIRE(packed.view().size() == 48);
  float f{};
  std::memcpy(&f, packed.view().data(), 4);
  CHECK(f == 0.25f);
  std::memcpy(&f, original.view().data(), 4);
  CHECK(f == 0.5f);
  for (auto b : packed.view().subspan(4, 12))
    CHECK(b == std::byte{});
}
TEST_CASE("显式等值覆盖可跨模板迁移，清除后恢复新默认值", "[rendering_material]") {
  parameter_desc fields[] = {{caors::guid::from_bytes({3}), "color", "color", caors::vec4{}},
                             {caors::guid::from_bytes({4}), "factor", "factor", 0.5f}};
  auto create = [&] {
    return material_template::create({.family = "surface",
                                      .library = fixture(),
                                      .shader = "f",
                                      .entry = "main",
                                      .binding = 0,
                                      .parameters = fields})
        .value();
  };
  material_instance instance(create());
  CHECK_FALSE(instance.has_override(caors::guid::from_bytes({4})).value());
  REQUIRE(instance.set(caors::guid::from_bytes({4}), 0.5f).ok());
  REQUIRE(instance.set(caors::guid::from_bytes({3}), caors::vec4{1, 0, 0, 1}).ok());
  fields[1].initial = 0.75f;
  REQUIRE(instance.migrate(create()).value().applied);
  CHECK(instance.has_override(caors::guid::from_bytes({4})).value());
  CHECK(std::get<float>(instance.get(caors::guid::from_bytes({4})).value()) == 0.5f);
  auto revision = instance.revision();
  CHECK(instance.has_override(caors::guid::from_bytes({99})).error() ==
        material_issue::invalid_parameter);
  CHECK(instance.clear_override(caors::guid::from_bytes({99})).error() ==
        material_issue::invalid_parameter);
  CHECK(instance.revision() == revision);
  REQUIRE(instance.clear_override(caors::guid::from_bytes({4})).ok());
  CHECK_FALSE(instance.has_override(caors::guid::from_bytes({4})).value());
  CHECK(instance.has_override(caors::guid::from_bytes({3})).value());
  CHECK(std::get<float>(instance.get(caors::guid::from_bytes({4})).value()) == 0.75f);
  auto packed = instance.pack().value();
  float value{};
  std::memcpy(&value, packed.view().data(), sizeof value);
  CHECK(value == 0.75f);
  REQUIRE(instance.clear_override(caors::guid::from_bytes({4})).ok());
  CHECK(instance.revision() == revision + 1);
}

TEST_CASE("迁移区分仅末字节不同的 GUID，重命名和布局变化不丢失参数", "[rendering_material]") {
  constexpr auto color_id = parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90001");
  constexpr auto factor_id = parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90002");
  parameter_desc fields[] = {{color_id, "color", "color", caors::vec4{}},
                             {factor_id, "factor", "factor", 1.f}};
  auto create = [&](const char* family, unsigned offset) {
    return material_template::create({.family = family,
                                      .library = fixture(offset),
                                      .shader = "f",
                                      .entry = "main",
                                      .binding = 0,
                                      .parameters = fields})
        .value();
  };
  material_instance instance(create("a", 16));
  caors::vec4 tint{0, 1, 0, 1};
  REQUIRE(instance.set(color_id, tint).ok());
  REQUIRE(instance.set(factor_id, 0.f).ok());
  fields[0].name = "renamed";
  CHECK(instance.migrate(create("b", 32)).failed());
  auto renamed = create("a", 32);
  CHECK(renamed.find_parameter("renamed").value() == color_id);
  CHECK(renamed.find_parameter("color").failed());
  auto report = instance.migrate(renamed).value();
  CHECK(report.applied);
  CHECK(report.retained.size() == 2);
  auto packed = instance.pack().value();
  CHECK(std::memcmp(packed.view().data() + 32, &tint, 16) == 0);
  fields[0].id = caors::guid::from_bytes({9});
  fields[1].initial = 1u;
  auto next = create("a", 16);
  auto revision = instance.revision();
  report = instance.migrate(next).value();
  CHECK_FALSE(report.applied);
  CHECK(report.removed == caors::vector<parameter_id>{color_id});
  CHECK(report.incompatible == caors::vector<parameter_id>{factor_id});
  CHECK(instance.revision() == revision);
  CHECK(std::get<caors::vec4>(instance.get(color_id).value()) == tint);
  CHECK(instance.migrate(next, migration_policy::drop_incompatible).value().applied);
  CHECK(std::get<std::uint32_t>(instance.get(factor_id).value()) == 1u);
}

TEST_CASE("通用材质仅接受已声明的四分量透明度参数", "[rendering_material]") {
  parameter_desc fields[] = {
      {caors::guid::from_bytes({3}), "color", "color", caors::vec4{0, 0, 0, 1}},
      {caors::guid::from_bytes({4}), "factor", "factor", 0.5f}};
  auto create = [&](std::optional<alpha_parameters> alpha) {
    return material_template::create({.family = "surface",
                                      .library = fixture(),
                                      .shader = "f",
                                      .entry = "main",
                                      .binding = 0,
                                      .parameters = fields,
                                      .resources = {},
                                      .alpha = alpha});
  };
  CHECK(create(alpha_parameters{caors::guid::from_bytes({3}), caors::guid::from_bytes({4})})
            .failed());
  CHECK(create(alpha_parameters{caors::guid::from_bytes({7}), caors::guid::from_bytes({3})})
            .failed());
  auto plain = create({}).value();
  material_instance instance(plain);
  CHECK(instance.set_alpha_mode(alpha_mode::mask).failed());
  auto covered =
      create(alpha_parameters{caors::guid::from_bytes({3}), caors::guid::from_bytes({3})}).value();
  CHECK(instance.migrate(covered).value().applied);
  CHECK(instance.set_alpha_mode(alpha_mode::blend).ok());
  CHECK(instance.migrate(plain).failed());
}

TEST_CASE("矩阵数组按反射主序写入，保留填充并拒绝不完整布局", "[rendering_material]") {
  constexpr auto fs = gpu::shader_stage::fragment;
  gpu::shader_binding bindings[] = {{0, 0, gpu::binding_kind::uniform_buffer, fs, 128}};
  gpu::shader_member field{"frames", 0, 0, 0, 48, 16, 64, 2, {3, 16, gpu::matrix_major::rows}};
  gpu::reflected_entry entries[] = {{"main", fs, bindings, {&field, 1}}};
  auto make = [&] {
    auto info = gpu::shader_reflection::create(entries).value();
    gpu::shader_artifact artifacts[] = {
        {"f", portable::artifact("sample", gpu::target_shader_format()).code, info}};
    parameter_desc args[] = {{caors::guid::from_bytes({1}), "frames", "frames",
                              caors::vector<caors::mat3>(2, caors::mat3{0.f})}};
    return material_template::create({.family = "m",
                                      .library = gpu::shader_library::load(artifacts).value(),
                                      .shader = "f",
                                      .entry = "main",
                                      .parameters = args})
        .value();
  };
  material_instance item(make());
  caors::vector<caors::mat3> values(2, caors::mat3{0.f});
  // 外部资源随本次编辑结束，成功提交后不得保留对该资源的借用。
  {
    std::pmr::monotonic_buffer_resource scratch;
    caors::vector<caors::mat3> temporary(2, caors::mat3{0.f}, &scratch);
    temporary[1][2][1] = 7;
    auto before = item.revision();
    REQUIRE(item.set(caors::guid::from_bytes({1}), std::move(temporary)).ok());
    REQUIRE(item.revision() == before + 1);
  }
  values[1][2][1] = 7;
  auto unchanged = item.revision();
  REQUIRE(item.set(caors::guid::from_bytes({1}), values).ok());
  CHECK(item.revision() == unchanged);
  auto check_bytes = [&](std::size_t offset) {
    std::array<std::byte, 128> expected{};
    float seven = 7;
    std::memcpy(expected.data() + offset, &seven, sizeof seven);
    auto packed = item.pack().value();
    CHECK(std::ranges::equal(packed.view(), expected));
  };
  check_bytes(64 + 16 + 8);
  auto revision = item.revision();
  CHECK(item.set(caors::guid::from_bytes({1}), caors::vector<caors::mat3>{caors::mat3{1.f}})
            .failed());
  values[0][1][2] = NAN;
  CHECK(item.set(caors::guid::from_bytes({1}), values).failed());
  CHECK(item.revision() == revision);
  field.matrix.major = gpu::matrix_major::columns;
  REQUIRE(item.migrate(make()).value().applied);
  check_bytes(64 + 32 + 4);
  for (auto invalid : {gpu::matrix_layout{3, 12, gpu::matrix_major::rows},
                       gpu::matrix_layout{4, 16, gpu::matrix_major::rows},
                       gpu::matrix_layout{3, 16, gpu::matrix_major::none}}) {
    field.matrix = invalid;
    CHECK(gpu::shader_reflection::create(entries).failed());
  }
}
} // namespace granit::rendering
