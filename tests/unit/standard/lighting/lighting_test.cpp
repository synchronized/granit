// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <granit/standard/lighting/lighting.h>

#include <granit/standard/post/post.h>
#include <limits>
namespace granit::rendering {
TEST_CASE("手动曝光的基准、相消和不可表示输入", "[standard_lighting]") {
  auto base = manual_exposure{}.linear_scale().value();
  CHECK(std::abs(base - 1.f / 1.2f) < 1e-6f);
  CHECK(manual_exposure{1, 0}.linear_scale().value() == base / 2);
  CHECK(manual_exposure{0, 1}.linear_scale().value() == base * 2);
  CHECK(manual_exposure{12, 12}.linear_scale().value() == base);
  for (float bad : {1000.f, -1000.f, std::numeric_limits<float>::infinity(),
                    std::numeric_limits<float>::quiet_NaN()}) {
    CHECK(manual_exposure{bad, 0}.linear_scale().failed());
    CHECK(manual_exposure{0, bad}.linear_scale().failed());
  }
}
TEST_CASE("光源采用米和传播方向，视图常量拥有数据并清零未用行", "[standard_lighting]") {
  light lights[] = {directional_light{{0, 0, -9}, 4, {1, 0.5f, 0}}, point_light{{1, 2, 3}, 12, 5.f},
                    spot_light{{{4, 5, 6}, 8, {}}, {0, -10, 0}, 0, 1}};
  auto block = forward_lighting::pack({1, 0, 3}, lights).value();
  lights[0] = point_light{};
  auto rows = block.values();
  CHECK(rows.size_bytes() == 1040);
  CHECK(rows[0] == caors::vec4{1, 0, 3, 3});
  CHECK(rows[2] == caors::vec4{0, 0, -1, 0});
  CHECK(rows[3] == caors::vec4{1, 0.5f, 0, 4});
  CHECK(rows[5] == caors::vec4{1, 2, 3, 1});
  CHECK(rows[6][3] == 5);
  CHECK(rows[7][3] == 12);
  CHECK(rows[9] == caors::vec4{4, 5, 6, 2});
  CHECK(rows[10] == caors::vec4{0, -1, 0, 0});
  CHECK(rows[12][0] == 1);
  CHECK(std::abs(rows[12][1] - std::cos(1.f)) < 1e-6f);
  for (auto& row : rows.subspan(13))
    CHECK(row == caors::vec4{});
}
TEST_CASE("光源输入拒绝非法范围和退化光锥，不截断超量灯", "[standard_lighting]") {
  auto reject = [](light l) { return forward_lighting::pack({0, 0, 0}, {&l, 1}).error(); };
  CHECK(reject(directional_light{{0, 0, 0}}) == light_issue::invalid_direction);
  CHECK(reject(directional_light{{0, 0, 1}, NAN}) == light_issue::invalid_intensity);
  CHECK(reject(point_light{{}, -1, {}}) == light_issue::invalid_intensity);
  CHECK(reject(point_light{{}, 1, {}, {1, -1, 1}}) == light_issue::invalid_color);
  CHECK(reject(point_light{{INFINITY, 0, 0}, 1, {}}) == light_issue::invalid_position);
  CHECK(reject(point_light{{}, 1, 0.f}) == light_issue::invalid_range);
  CHECK(reject(spot_light{{}, {1, 0, 0}, 1, 1}) == light_issue::invalid_cone);
  CHECK(reject(spot_light{{}, {1, 0, 0}, 0, 2}) == light_issue::invalid_cone);
  CHECK(forward_lighting::pack({NAN, 0, 0}, {}).error() == light_issue::invalid_eye);
  std::array<light, 17> lights;
  CHECK(forward_lighting::pack({}, lights).error() == light_issue::capacity);
  CHECK(forward_lighting::pack({}, std::span(lights).first(16)).ok());
  CHECK(forward_lighting::pack({}, {}).value().values()[0][3] == 0);
}
} // namespace granit::rendering
