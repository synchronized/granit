// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../support/shaders/native.h"
#include <caors/base/sha256.h>
#include <catch2/catch_test_macros.hpp>
#include <granit/gpu/shader_library.h>
#include <vector>

namespace {
using namespace granit::gpu;

// 独立构造 v2 小端样本，覆盖长度字段和重新计算摘要后的非法内容。
std::vector<std::byte> sample(bool specialized = false) {
  std::vector<std::byte> bytes;
  auto number = [&](std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
      bytes.push_back(static_cast<std::byte>((value >> (8 * i)) & 255));
  };
  auto text = [&](std::string_view value) {
    number(static_cast<std::uint32_t>(value.size()));
    auto raw = std::as_bytes(std::span(value));
    bytes.insert(bytes.end(), raw.begin(), raw.end());
  };
  number(0x48535247);
  number(2);
  number(2);
  number(specialized ? 2 : 3);
  text("main");
  number(0);
  number(specialized ? 1 : 0);
  if (specialized) {
    text("samples");
    number(7);
    number(1);
    number(static_cast<std::uint32_t>(-4));
    text("@id(7) override samples:i32 = -4; @fragment fn main()->@location(0) vec4f {return "
         "vec4f(f32(samples));}");
    return bytes;
  }
  text("@compute @workgroup_size(1) fn main() {}");
  return bytes;
}

void seal(std::vector<std::byte>& bytes) {
  auto digest = caors::sha256(bytes).value();
  bytes.insert(bytes.end(), digest.begin(), digest.end());
}

TEST_CASE("编码着色器整批加载并持有输入", "[resource]") {
  auto bytes = sample();
  seal(bytes);
  std::string name = "task";
  encoded_shader pair[] = {{name, bytes}, {name, bytes}};
  CHECK(shader_library::load_encoded({}).failed());
  CHECK(shader_library::load_encoded(pair).failed());
  pair[1].name = "other";
  auto result = shader_library::load_encoded(pair);
  REQUIRE(result.ok());
  bytes.front() ^= std::byte{1};
  CHECK(shader_library::load_encoded(pair).failed());
  name.clear();
  bytes.clear();
  auto* item = result.value().find("task", detail::shader_access::wgsl_format);
  REQUIRE(item != nullptr);
  CHECK(item->reflection.find("main", shader_stage::compute) != nullptr);
  CHECK(item->reflection.find("main", shader_stage::fragment) == nullptr);
  CHECK(item->reflection.find("missing", shader_stage::compute) == nullptr);
  CHECK(result.value().find("task", detail::shader_access::spirv_format) == nullptr);
  CHECK(std::string_view(static_cast<const char*>(item->code.data()),
                         static_cast<std::size_t>(item->code.count())) ==
        "@compute @workgroup_size(1) fn main() {}");
}

TEST_CASE("v2 特化项拒绝旧版本、错误类型和越界编号", "[resource]") {
  auto load = [](std::vector<std::byte> bytes) {
    seal(bytes);
    encoded_shader input{"color", bytes};
    return shader_library::load_encoded({&input, 1});
  };
  auto library = load(sample(true));
  REQUIRE(library.ok());
  auto* shader = library.value().find("color", detail::shader_access::wgsl_format);
  REQUIRE(shader);
  auto* entry = shader->reflection.find("main", shader_stage::fragment);
  REQUIRE(entry);
  REQUIRE(entry->constants.size() == 1);
  CHECK(entry->constants.front().default_value == -4);
  CHECK(entry->specialize("samples", 8) == pipeline_constant{7, 8});
  // 魔数之后是版本。名称长度与 samples 之后依次是编号、类型和默认值。
  for (auto offset : {4u, 45u, 47u}) {
    auto bytes = sample(true);
    bytes[offset] = offset == 4 ? std::byte{1} : std::byte{255};
    CHECK(load(std::move(bytes)).failed());
  }
}

TEST_CASE("特化项按阶段独立映射并深复制名称", "[resource]") {
  std::string name = "samples";
  reflected_constant values[] = {{name, 7, -4}, {name, 3, -4}};
  reflected_entry entries[] = {{"vs", shader_stage::vertex, {}, {}, {values, 1}},
                               {"fs", shader_stage::fragment, {}, {}, {values + 1, 1}}};
  auto result = shader_reflection::create(entries);
  REQUIRE(result.ok());
  entries[0].constants = values;
  CHECK(shader_reflection::create(entries).failed());
  values[1] = {"other", 7, 0};
  CHECK(shader_reflection::create(entries).failed());
  values[1].id = 65536;
  CHECK(shader_reflection::create(entries).failed());
  name.clear();
  auto vs = result.value().find("vs", shader_stage::vertex);
  auto fs = result.value().find("fs", shader_stage::fragment);
  REQUIRE(vs);
  REQUIRE(fs);
  REQUIRE(vs->constants.size() == 1);
  CHECK(vs->constants.front().default_value == -4);
  CHECK(vs->specialize("samples", 0) == pipeline_constant{7, 0});
  CHECK(fs->specialize("samples", 8) == pipeline_constant{3, 8});
  CHECK_FALSE(fs->specialize("missing", 8));
}

TEST_CASE("编码着色器拒绝截断、未知版本和长度越界", "[resource]") {
  auto valid = sample();
  seal(valid);
  auto rejected = [&](std::span<const std::byte> data) {
    encoded_shader inputs[] = {{"ok", valid}, {"bad", data}};
    return shader_library::load_encoded(inputs).failed();
  };
  for (std::size_t n = 0; n < valid.size(); ++n)
    CHECK(rejected(std::span(valid).first(n)));
  for (auto offset : {0u, 4u, 8u, 12u, 16u, 24u, 28u, 32u}) {
    auto bad = sample();
    bad[offset] = std::byte{255};
    seal(bad);
    CHECK(rejected(bad));
  }
  auto trailing = sample();
  trailing.push_back(std::byte{0});
  seal(trailing);
  CHECK(rejected(trailing));
}
} // namespace
