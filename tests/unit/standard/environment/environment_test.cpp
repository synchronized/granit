// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <granit/standard/environment/environment.h>

namespace granit::rendering {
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
