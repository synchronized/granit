// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../support/shaders/library.h"
#include "shader/decode.h"
#include "shader/formats/spirv.h"
#include "shader/formats/wgsl.h"
#include <algorithm>
#include <caors/base/sha256.h>
#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <granit/gpu/shader_library.h>
#include <optional>
#include <vector>

namespace {
using namespace granit::gpu;

TEST_CASE("原生代码视图借用原地址，按目标单位保留输入范围", "[resource]") {
  const std::uint32_t words[] = {0x07230203u, 0x10000u};
  const auto binary = shader_code::from_native<shader_format::spirv>(words);
  CHECK(binary.format() == shader_format::spirv);
  CHECK(binary.data() == words);
  CHECK(binary.count() == std::size(words));

  const char text[] = {'a', 'b', 'c'};
  const auto source = shader_code::from_native<shader_format::wgsl>({text, 2});
  CHECK(source.format() == shader_format::wgsl);
  CHECK(source.data() == text);
  CHECK(source.count() == 2);
}

TEST_CASE("格式操作表按目标校验，移动后的模块自持最终存储", "[resource]") {
  constexpr auto& spirv = detail::shader_format_ops_v<shader_format::spirv>;
  constexpr auto& wgsl = detail::shader_format_ops_v<shader_format::wgsl>;
  CHECK(detail::find_shader_ops(spirv.format) == &spirv);
  CHECK(detail::find_shader_ops(wgsl.format) == &wgsl);
  CHECK_FALSE(detail::find_shader_ops(shader_format::invalid));
  const auto binary = portable::artifact("fixed", spirv.format).code;
  REQUIRE(spirv.validate(binary));
  CHECK_FALSE(wgsl.validate(binary));
  CHECK(wgsl.copy(binary).failed());
  CHECK(wgsl.decode({}).failed());
  CHECK(spirv.decode({}).failed());
  auto copy = spirv.copy(binary);
  REQUIRE(copy.ok());
  CHECK(copy.value().view().data() != binary.data());

  // 刻意偏移一字节，不能把归档地址直接当作字数组使用。
  std::vector<std::byte> input{std::byte{}};
  for (auto word : std::span(static_cast<const std::uint32_t*>(binary.data()),
                             static_cast<std::size_t>(binary.count())))
    for (unsigned i = 0; i < 4; ++i)
      input.push_back(static_cast<std::byte>(word >> (8 * i)));
  auto bytes = std::span(input).subspan(1);
  CHECK(spirv.validate_bytes(bytes));
  CHECK_FALSE(spirv.validate_bytes(bytes.subspan(1)));
  CHECK(spirv.decode(bytes.subspan(1)).failed());
  auto decoded = spirv.decode(bytes);
  REQUIRE(decoded.ok());
  auto original = decoded.value().view();
  auto moved = std::move(decoded).value();
  CHECK_FALSE(decoded.value().view().data());
  CHECK(moved.view().data() == original.data());
  CHECK(reinterpret_cast<std::uintptr_t>(moved.view().data()) % alignof(std::uint32_t) == 0);
  std::ranges::fill(input, std::byte{});
  CHECK_FALSE(spirv.validate_bytes(bytes));
  CHECK(spirv.decode(bytes).failed());
  CHECK(moved == copy.value());

  char text[] = {'a', 'b', 'c'};
  auto source = shader_code::from_native<shader_format::wgsl>({text, sizeof(text)});
  REQUIRE(wgsl.validate(source));
  CHECK_FALSE(spirv.validate(source));
  CHECK(spirv.copy(source).failed());
  auto from_text = wgsl.decode(std::as_bytes(std::span(text)));
  REQUIRE(from_text.ok());
  text[1] = 0;
  CHECK(wgsl.decode(std::as_bytes(std::span(text))).failed());
  moved = std::move(from_text).value();
  CHECK_FALSE(from_text.value().view().data());
  CHECK(moved.view().count() == 3);
  CHECK(std::memcmp(moved.view().data(), "abc", 3) == 0);
  CHECK_FALSE(moved == copy.value());
}

// 独立构造 v2 小端样本，覆盖长度字段和重新计算摘要后的非法内容。
std::vector<std::byte> sample(bool specialized = false, std::optional<std::uint32_t> binding = {},
                              std::optional<std::uint32_t> sampling = {}, bool foreign = false) {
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
  number(sampling ? 4 : 2);
  number(foreign ? 2 : 1);
  number(specialized ? 2 : 3);
  text("main");
  number(binding ? 1 : 0);
  if (binding) {
    number(0); // 组
    number(0); // 槽
    number(*binding);
    number(0); // 最小范围
    if (sampling)
      number(*sampling);
    number(0); // 成员数
  }
  number(specialized ? 1 : 0);
  if (specialized) {
    text("samples");
    number(7);
    number(1);
    number(static_cast<std::uint32_t>(-4));
  }
  if (foreign) {
    text("@compute @workgroup_size(1) fn main() {}");
  } else {
    // 契约测试的模拟设备固定使用 SPIR-V。
    const auto code = portable::artifact(specialized ? "mask_color" : "fixed").code;
    number(static_cast<std::uint32_t>(code.count() * 4));
    for (auto word : std::span(static_cast<const std::uint32_t*>(code.data()),
                               static_cast<std::size_t>(code.count())))
      number(word);
  }
  return bytes;
}

void seal(std::vector<std::byte>& bytes) {
  auto digest = caors::sha256(bytes).value();
  bytes.insert(bytes.end(), digest.begin(), digest.end());
}

TEST_CASE("单目标程序库校验文件、分块与精确查询", "[resource]") {
  auto payload = sample();
  seal(payload);
  std::vector<std::byte> dir, file;
  auto put = [](auto& out, std::uint64_t n, unsigned width = 4) {
    for (unsigned i = 0; i < width; ++i)
      out.push_back(static_cast<std::byte>((n >> (8 * i)) & 255));
  };
  auto name = [&](std::string_view s) {
    put(dir, s.size());
    auto raw = std::as_bytes(std::span(s));
    dir.insert(dir.end(), raw.begin(), raw.end());
  };
  put(dir, 0x44535247);
  put(dir, 1);
  put(dir, 1);
  put(dir, 1);
  put(dir, payload.size(), 8);
  auto hash_offset = dir.size();
  auto hash = caors::sha256(payload).value();
  dir.insert(dir.end(), hash.begin(), hash.end());
  name("test");
  name("task");
  put(dir, 1);
  auto selection_offset = dir.size();
  put(dir, 0);
  put(dir, 1);
  put(dir, 3);
  auto id = dir.size();
  put(dir, 0);
  name("alias");
  name("main");
  seal(dir);
  put(file, 0x4c535247);
  put(file, 1);
  put(file, 40 + dir.size() + payload.size(), 8);
  put(file, 32, 8);
  put(file, dir.size(), 8);
  file.insert(file.end(), dir.begin(), dir.end());
  put(file, 40 + dir.size(), 8);
  file.insert(file.end(), payload.begin(), payload.end());
  auto loaded = shader_library::load_archive(file);
  std::span<const std::byte> blocks[] = {payload};
  auto parts = shader_library::load_parts({dir, blocks});
  REQUIRE(loaded.ok());
  REQUIRE(parts.ok());
  CHECK(shader_library::load_parts({dir, {}}).failed());
  // 一个计算入口，带一个整型泛型实参。空选择不能匹配这个变体。
  std::vector<std::byte> selection;
  for (auto word : {0, 3, 1, 2, 42})
    put(selection, word);
  auto variant = dir;
  variant.resize(variant.size() - 32);
  variant[selection_offset] = static_cast<std::byte>(selection.size());
  variant.insert(variant.begin() + selection_offset + 4, selection.begin(), selection.end());
  seal(variant);
  auto selected = shader_library::load_parts({variant, blocks});
  REQUIRE(selected.ok());
  CHECK(selected.value().find_program("test", "task", selection));
  CHECK_FALSE(selected.value().find_program("test", "task"));
  selection.back() ^= std::byte{1};
  CHECK_FALSE(selected.value().find_program("test", "task", selection));
  // 分块和目录摘要均正确，只有 GRSH 自身的摘要损坏。
  auto corrupt = payload;
  corrupt.back() ^= std::byte{1};
  auto outer = caors::sha256(corrupt).value();
  auto updated = dir;
  updated.resize(updated.size() - 32);
  std::copy(outer.begin(), outer.end(), updated.data() + hash_offset);
  seal(updated);
  std::span<const std::byte> bad_blocks[] = {corrupt};
  CHECK(shader_library::load_parts({updated, bad_blocks}).failed());
  dir.resize(dir.size() - 32);
  dir[id] = std::byte{1};
  seal(dir);
  CHECK(shader_library::load_parts({dir, blocks}).failed());
  for (auto index : std::vector<std::size_t>{4, 8, 16, 24, 32, 32 + dir.size(), file.size() - 1}) {
    file[index] ^= std::byte{1};
    CHECK(shader_library::load_archive(file).failed());
    file[index] ^= std::byte{1};
  }
  file.pop_back();
  CHECK(shader_library::load_archive(file).failed());
  file.clear();
  dir.clear();
  payload.clear();
  CHECK(loaded.value().has_programs());
  auto retained = parts.value().find_program({"test", "task", target_shader_format()});
  REQUIRE(retained);
  for (auto lib : {loaded.value(), parts.value()}) {
    auto program = lib.find_program("test", "task");
    CHECK_FALSE(lib.find_program("test", "missing"));
    CHECK_FALSE(lib.find_program("test", "task", hash));
    CHECK_FALSE(lib.find_program({"test", "task"}));
    REQUIRE(program);
    REQUIRE(program->compute);
    CHECK_FALSE(program->vertex);
    REQUIRE(lib.find("alias", target_shader_format()));
    CHECK(program->compute->code.data() == lib.find("alias", target_shader_format())->code.data());
    CHECK_FALSE(lib.find_program({"test", "task", shader_format::wgsl}));
    CHECK_FALSE(lib.find_program({"test", "task", target_shader_format(), hash}));
  }
  parts.value() = {};
  REQUIRE(retained->compute);
  CHECK(retained->compute->reflection.find("main", shader_stage::compute));
  CHECK(retained->compute->name == "alias");
  CHECK(retained->compute->code.count() > 0);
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
  auto* item = result.value().find("task", target_shader_format());
  REQUIRE(item != nullptr);
  CHECK(item->reflection.find("main", shader_stage::compute) != nullptr);
  CHECK(item->reflection.find("main", shader_stage::fragment) == nullptr);
  CHECK(item->reflection.find("missing", shader_stage::compute) == nullptr);
  CHECK(result.value().find("task", shader_format::wgsl) == nullptr);
  auto original = portable::artifact("fixed").code;
  REQUIRE(item->code.count() == original.count());
  CHECK(std::memcmp(item->code.data(), original.data(), original.count() * 4) == 0);
}

TEST_CASE("反射按资源种类检查最小字节数并拒绝未知枚举", "[resource]") {
  shader_binding b{0, 0, binding_kind::uniform_buffer, shader_stage::vertex, 16};
  reflected_entry entry{"main", shader_stage::vertex, std::span(&b, 1), {}, {}};
  auto valid = [&] { return shader_reflection::create(std::span(&entry, 1)).ok(); };
  for (auto kind : {binding_kind::uniform_buffer, binding_kind::read_only_storage,
                    binding_kind::storage_buffer}) {
    b.kind = kind;
    CHECK(valid());
  }
  for (auto kind : {binding_kind::texture, binding_kind::sampler}) {
    b.kind = kind;
    CHECK_FALSE(valid());
  }
  b.min_size = 0;
  CHECK(valid());
  b.kind = static_cast<binding_kind>(255);
  CHECK_FALSE(valid());
}

TEST_CASE("GRSH v2 绑定编号独立于公共枚举并拒绝高位截断", "[resource]") {
  auto load = [](std::uint32_t id) {
    auto bytes = sample(false, id);
    seal(bytes);
    encoded_shader input{"task", bytes};
    return shader_library::load_encoded({&input, 1});
  };
  constexpr binding_kind expected[] = {binding_kind::uniform_buffer, binding_kind::texture,
                                       binding_kind::sampler, binding_kind::storage_buffer,
                                       binding_kind::read_only_storage};
  for (std::uint32_t id = 1; id <= std::size(expected); ++id) {
    auto lib = load(id);
    REQUIRE(lib.ok());
    auto* shader = lib.value().find("task", target_shader_format());
    REQUIRE(shader);
    auto* entry = shader->reflection.find("main", shader_stage::compute);
    REQUIRE(entry);
    REQUIRE(entry->bindings.size() == 1);
    CHECK(entry->bindings[0].kind == expected[id - 1]);
  }
  for (auto id : {0u, 6u, 257u})
    CHECK(load(id).failed());
}

TEST_CASE("GRSH v4 校验采样编号及其绑定类型", "[resource]") {
  auto load = [](unsigned kind, unsigned tag) {
    auto bytes = sample(false, kind, tag);
    seal(bytes);
    encoded_shader input{"task", bytes};
    return shader_library::load_encoded({&input, 1});
  };
  for (unsigned tag : {2u, 3u, 4u}) {
    REQUIRE(load(2, tag).ok());
    CHECK(load(3, tag).failed());
    CHECK(load(1, tag).failed());
  }
  CHECK(load(3, 5).ok());
  for (unsigned tag : {0u, 5u, 6u, 258u})
    CHECK(load(2, tag).failed());
}

TEST_CASE("v2 特化项拒绝旧版本、错误类型和越界编号", "[resource]") {
  auto load = [](std::vector<std::byte> bytes) {
    seal(bytes);
    encoded_shader input{"color", bytes};
    return shader_library::load_encoded({&input, 1});
  };
  auto library = load(sample(true));
  REQUIRE(library.ok());
  auto* shader = library.value().find("color", target_shader_format());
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
  auto foreign = sample(false, {}, {}, true);
  auto checked = detail::decode_stage_body(foreign);
  REQUIRE(checked.ok());
  CHECK(checked.value().format == shader_format::wgsl);
  CHECK_FALSE(checked.value().source);
  CHECK(checked.value().reflection.entries().empty());
  auto retained = detail::decode_stage_body(sample());
  REQUIRE(retained.ok());
  REQUIRE(retained.value().source);
  CHECK_FALSE(retained.value().reflection.entries().empty());
  seal(foreign);
  encoded_shader mixed[] = {{"task", foreign}, {"task", valid}};
  CHECK(shader_library::load_encoded({mixed, 1}).failed());
  auto active = shader_library::load_encoded(mixed);
  REQUIRE(active.ok());
  CHECK_FALSE(active.value().find("task", shader_format::wgsl));
  auto broken = sample(false, {}, {}, true);
  broken.back() = std::byte{};
  seal(broken);
  mixed[0].bytes = broken;
  CHECK(shader_library::load_encoded(mixed).failed());
  REQUIRE(active.value().find("task"));
  CHECK(active.value().find("task")->code.format() == target_shader_format());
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
  // 格式和阶段的低字节仍合法，完整编号无效。
  for (auto offset : {9u, 13u}) {
    auto bad = sample();
    bad[offset] = std::byte{1};
    seal(bad);
    CHECK(rejected(bad));
  }
  // 摘要和长度都合法，任何目标的载荷损坏都必须使整批加载失败。
  auto binary = sample(false, {}, {}, true);
  binary[8] = std::byte{1}; // 将文本标记为 SPIR-V，缺少有效模块头。
  seal(binary);
  CHECK(rejected(binary));
  auto text = sample(false, {}, {}, true);
  text.back() = std::byte{0};
  seal(text);
  CHECK(rejected(text));
  auto trailing = sample();
  trailing.push_back(std::byte{0});
  seal(trailing);
  CHECK(rejected(trailing));
}
} // namespace
