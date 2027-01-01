// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../../src/standard/environment/uniform.h"
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <granit/standard/environment/environment.h>

namespace granit::rendering {
TEST_CASE("小型环境图集精确展开尾数并在半精度越界时回退", "[standard_environment]") {
  std::vector<caors::vec3> faces(24, caors::vec3{1, 1, 1});
  auto asset = environment_asset::bake(2, faces, 16).value();
  auto bytes = asset.bytes();
  std::vector<std::byte> copy(bytes.begin(), bytes.end());
  copy[8] = std::byte{1};
  copy[9] = std::byte{255};
  copy[11] = std::byte{128};
  copy[8 + 6 * 32 * 4] = std::byte{1};
  auto linear = detail::linear_atlas(environment_asset::load(copy).value());
  REQUIRE(linear.size() == bytes.size() - 8);
  CHECK(linear[0] == 0x3c00);
  CHECK(linear[1] == 0x5bf8);
  CHECK(linear[6 * 32 * 4] == 0x3c00);
  for (auto exponent : {113, 137}) {
    copy[11] = static_cast<std::byte>(exponent);
    CHECK(detail::linear_atlas(environment_asset::load(copy).value()).empty());
  }
}

TEST_CASE("多级线性图集只展开有效面并保留查找表", "[standard_environment]") {
  std::vector<caors::vec3> faces(6 * 4 * 4, caors::vec3{1, 1, 1});
  auto asset = environment_asset::bake(4, faces, 16).value();
  auto bytes = asset.bytes();
  std::vector<std::byte> copy(bytes.begin(), bytes.end());
  auto set = [&](unsigned x, unsigned y, unsigned e) {
    auto i = 8 + 4 * (32 * y + x);
    copy[i] = std::byte{1};
    copy[i + 3] = static_cast<std::byte>(e);
    return i - 8;
  };
  auto a = set(23, 3, 128);
  auto b = set(11, 5, 129);
  auto c = set(5, 6, 130);
  auto d = set(23, 11, 131);
  auto pad = set(12, 5, 160);
  auto gap = set(0, 7, 160);
  auto table = set(31, 43, 160);
  auto linear = detail::linear_atlas(environment_asset::load(copy).value());
  REQUIRE(linear.size() == bytes.size() - 8);
  CHECK(linear[a] == 0x3c00);
  CHECK(linear[b] == 0x4000);
  CHECK(linear[c] == 0x4400);
  CHECK(linear[d] == 0x4800);
  CHECK(linear[pad] == 0);
  CHECK(linear[gap] == 0);
  CHECK(linear[table] == 0x3c00);
  set(5, 6, 160);
  CHECK(detail::linear_atlas(environment_asset::load(copy).value()).empty());
}

TEST_CASE("六方向环境光按面解码并平均漫反射中心四点", "[standard_environment]") {
  std::vector<caors::vec3> faces(6 * 4 * 4, caors::vec3{1, 1, 1});
  auto asset = environment_asset::bake(4, faces, 16).value();
  auto bytes = asset.bytes();
  std::vector<std::byte> copy(bytes.begin(), bytes.end());
  for (unsigned face = 0; face < 6; ++face)
    for (unsigned y = 1; y <= 2; ++y)
      for (unsigned x = 1; x <= 2; ++x) {
        auto i = 8 + 4 * ((8 + y) * 32 + 4 * face + x);
        copy[i] = static_cast<std::byte>(face + 1);
        copy[i + 1] = static_cast<std::byte>(y);
        copy[i + 2] = std::byte{3};
        copy[i + 3] = static_cast<std::byte>(127 + x);
      }
  auto axes = detail::ambient_axes(environment_asset::load(copy).value());
  for (unsigned face = 0; face < 6; ++face) {
    CHECK(std::abs(axes[face].x - float(face + 1) * 1.5f / 255.f) < 1e-6f);
    CHECK(std::abs(axes[face].y - 2.25f / 255.f) < 1e-6f);
    CHECK(std::abs(axes[face].z - 4.5f / 255.f) < 1e-6f);
  }
}

TEST_CASE("环境离线标定与加载共享同一尺度", "[standard_environment]") {
  std::vector<caors::vec3> faces(6 * 4 * 4, caors::vec3{1, 1, 1});
  auto a = environment_asset::bake(4, faces, 64).value();
  for (auto& p : faces)
    p = {8, 8, 8};
  auto b = environment_asset::bake(4, faces, 64).value();
  CHECK(std::ranges::equal(a.bytes(), b.bytes()));
  auto bytes = a.bytes();
  auto value = [&](unsigned row) {
    auto i = 8 + row * 32 * 4;
    return std::ldexp(std::to_integer<int>(bytes[i]) / 255.,
                      std::to_integer<int>(bytes[i + 3]) - 128);
  };
  for (auto row : {0u, 4u, 6u, 8u})
    CHECK(std::abs(value(row) - 0.31831) < 0.002);
  auto loaded = environment_asset::load(bytes).value();
  CHECK(loaded.bytes().data() != bytes.data());
  REQUIRE(detail::uniform_environment(a));
  REQUIRE(detail::uniform_environment(loaded));
  auto change = [&](unsigned x, unsigned y) {
    std::vector<std::byte> copy(bytes.begin(), bytes.end());
    copy[8 + (y * 32 + x) * 4] ^= std::byte{1};
    return environment_asset::load(copy).value();
  };
  // 最后一个面的末纹素分别属于三层镜面和漫反射。任一差异都须保留方向采样。
  for (auto [x, y] : {std::pair{23u, 3u}, {11u, 5u}, {5u, 6u}, {23u, 11u}})
    CHECK_FALSE(detail::uniform_environment(change(x, y)));
  CHECK(detail::uniform_environment(change(24, 0)));
  CHECK(detail::uniform_environment(change(0, 7)));
  CHECK(detail::uniform_environment(change(0, 12)));
  CHECK(environment_asset::load(bytes.subspan(1)).failed());
  CHECK(environment_asset::load(bytes.first(bytes.size() - 1)).failed());
  CHECK(environment_asset::bake(3, faces).failed());
  CHECK(environment_asset::bake(4, faces, 0).failed());
  faces[0][0] = NAN;
  CHECK(environment_asset::bake(4, faces).failed());
  faces[0][0] = -1;
  CHECK(environment_asset::bake(4, faces).failed());
  std::fill(faces.begin(), faces.end(), caors::vec3{});
  CHECK(environment_asset::bake(4, faces).failed());
}
} // namespace granit::rendering
