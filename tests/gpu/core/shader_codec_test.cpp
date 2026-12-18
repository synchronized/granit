// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/base/sha256.h>
#include <catch2/catch_test_macros.hpp>
#include <granit/gpu/shader_library.h>
#include <vector>

namespace {
using namespace granit::gpu;

// 独立构造 v1 小端样本，覆盖长度字段和重新计算摘要后的非法内容。
std::vector<std::byte> sample() {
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
  number(1);
  number(2);
  number(3);
  text("main");
  number(0);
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
  auto* item = result.value().find("task", shader_format::wgsl);
  REQUIRE(item != nullptr);
  CHECK(item->reflection.find("main", shader_stage::compute) != nullptr);
  CHECK(std::string_view(static_cast<const char*>(item->code.data()),
                         static_cast<std::size_t>(item->code.count())) ==
        "@compute @workgroup_size(1) fn main() {}");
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
  for (auto offset : {0u, 4u, 8u, 12u, 16u, 24u, 28u}) {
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
