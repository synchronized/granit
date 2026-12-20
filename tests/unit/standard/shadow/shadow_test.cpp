// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <granit/standard/shadow/shadow.h>
#include <limits>
#include <numbers>

namespace granit::rendering {
TEST_CASE("方向光分级稳定并独立收集相机背后的遮挡物", "[standard_shadow]") {
  scene world(1);
  object items[3];
  for (auto& item : items)
    item.levels = {{0, {}}};
  items[0].bounds = caors::math::sphere{{0, 0, 100}, 1};
  items[1].bounds = caors::math::aabb{{-1, -1, -5}, {1, 1, -4}};
  items[2].bounds = caors::math::sphere{{500, 0, 0}, 1};
  REQUIRE(world.replace({1, 0}, items).ok());
  auto source = world.publish().value();
  shadow_camera camera;
  auto a = shadow_plan::directional(source, camera, {}).value();
  REQUIRE(a.layers().size() == 4);
  CHECK(a.resolution() == 2048);
  camera.eye.x = 0.0001f;
  auto b = shadow_plan::directional(source, camera, {}).value();
  auto edge = camera.near_distance;
  for (std::size_t i = 0; i < 4; ++i) {
    auto& layer = a.layers()[i];
    CHECK(layer.near_distance == edge);
    CHECK(layer.far_distance > edge);
    edge = layer.far_distance;
    REQUIRE(layer.casters.visible().size() == 2);
    CHECK(layer.casters.visible()[0].index == 0);
    CHECK(layer.view_projection == b.layers()[i].view_projection);
    auto clip = layer.view_projection * caors::math::vec4{0, 0, -edge, 1};
    CHECK(clip.z >= 0);
    CHECK(clip.z <= clip.w);
  }
  CHECK(edge == 150);
  camera.orthographic_height = 4.f;
  camera.near_distance = 1;
  camera.far_distance = 11;
  auto ortho = shadow_plan::directional(source, camera, {{0, -1, 0}}, {512, 2}).value();
  CHECK(ortho.layers()[0].far_distance == 6);
  CHECK(ortho.layers()[1].far_distance == 11);
  CHECK(shadow_plan::directional(source, camera, {}, {512, 5}).failed());
  for (float bias : {-0.1f, 1.f, std::numeric_limits<float>::quiet_NaN()})
    CHECK(shadow_plan::directional(source, camera, {}, {.depth_bias = bias}).failed());
  CHECK(shadow_plan::directional(source, camera, {}, {.depth_bias = 0}).ok());
  CHECK(shadow_plan::directional(source, camera, {{0, 0, 0}}).failed());
  camera.up = camera.forward;
  CHECK(shadow_plan::directional(source, camera, {}).failed());
}
TEST_CASE("聚光阴影随光源位置和范围裁剪", "[standard_shadow]") {
  scene world(1);
  object item;
  item.bounds = caors::math::sphere{{20, 0, -4}, 0.1f};
  item.levels = {{0, {}}};
  REQUIRE(world.replace({1, 0}, {&item, 1}).ok());
  auto source = world.publish().value();
  spot_light lamp;
  lamp.source.position = {20, 0, 0};
  lamp.source.range = 5.f;
  auto a = shadow_plan::spot(source, {}, lamp).value();
  REQUIRE(a.layers().size() == 1);
  CHECK(a.layers()[0].far_distance == 5);
  CHECK(a.layers()[0].casters.visible().size() == 1);
  lamp.source.range = 3.f;
  CHECK(shadow_plan::spot(source, {}, lamp).value().layers()[0].casters.visible().empty());
  lamp.outer = std::numbers::pi_v<float> / 2;
  CHECK(shadow_plan::spot(source, {}, lamp).failed());
}
} // namespace granit::rendering
