// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <granit/standard/canvas/canvas.h>
#include <granit/standard/debug/debug_draw.h>
#include <limits>

namespace {
using namespace granit::rendering;
TEST_CASE("Canvas 保持顺序且拒绝无效输入", "[standard_canvas]") {
  canvas_list list;
  canvas_vertex v[3]{};
  std::uint32_t ok[] = {0, 1, 2}, bad[] = {0, 1, 3};
  canvas_state clip{{}, {}, canvas_rect{0, 0, 1, 1}};
  REQUIRE(list.append(v, ok).ok());
  REQUIRE(list.append(v, bad).failed());
  REQUIRE(list.append(v, std::span(ok).first(2)).failed());
  REQUIRE(list.fill_rect({0, 0, 1, 1}, {1, 1, 1, 2}).failed());
  REQUIRE(list.append(v, ok).ok());
  REQUIRE(list.batch_count() == 1);
  REQUIRE(list.append(v, ok, clip).ok());
  REQUIRE(list.append(v, ok).ok());
  clip.clip->width = 0;
  REQUIRE(list.append(v, ok, clip).ok());
  clip.clip->width = -1;
  REQUIRE(list.append(v, ok, clip).failed());
  v[1].uv[0] = std::numeric_limits<float>::infinity();
  REQUIRE(list.append(v, ok).failed());
  REQUIRE(list.batch_count() == 3);
  list.clear();
  REQUIRE(list.batch_count() == 0);
}
TEST_CASE("调试列表按批校验容量和颜色，转换后可复用", "[standard_canvas]") {
  debug_list list{2};
  screen_primitive items[] = {screen_line{{{0, 0}}, {{3, 4}}, 1},
                              screen_triangle{{{0, 0}}, {{1, 0}}, {{1, 1}}}};
  std::get<screen_line>(items[0]).width = 0;
  REQUIRE(list.append(items).error() == debug_issue::invalid_parameter);
  REQUIRE(list.size() == 0);
  std::get<screen_line>(items[0]).width = 1;
  std::get<screen_triangle>(items[1]).a.color[0] = -1;
  REQUIRE(list.append(items).failed());
  REQUIRE(list.size() == 0);
  std::get<screen_triangle>(items[1]).a.color[0] = 1;
  REQUIRE(list.append(items).ok());
  REQUIRE(list.append(items).error() == debug_issue::capacity);
  REQUIRE(list.size() == 2);
  canvas_list canvas;
  REQUIRE(list.append_screen_to(canvas, canvas_rect{0, 0, -1, 1}).failed());
  REQUIRE(canvas.batch_count() == 0);
  REQUIRE(list.append_screen_to(canvas).ok());
  REQUIRE(canvas.batch_count() == 1);
  REQUIRE(list.size() == 2);
  list.clear();
  REQUIRE(list.size() == 0);
  screen_primitive point[] = {screen_line{{{0, 0}}, {{0, 0}}, 2}};
  REQUIRE(list.append(point).ok());
  REQUIRE(list.append_screen_to(canvas, canvas_rect{1, 1, 2, 2}).ok());
  REQUIRE(canvas.batch_count() == 1);
}
TEST_CASE("调试列表按空间转换并共享容量", "[standard_canvas]") {
  debug_list list{2};
  world_primitive world[] = {world_line{{{0, 0, 0}}, {{1, 1, 1}}, 1}, world_triangle{}};
  std::get<world_triangle>(world[1]).a.position.x = std::numeric_limits<float>::infinity();
  CHECK(list.append(world).failed());
  CHECK(list.size() == 0);
  REQUIRE(list.append(std::span(world).first(1)).ok());
  canvas_list canvas;
  CHECK(list.append_screen_to(canvas).ok());
  CHECK(canvas.batch_count() == 0);
  screen_primitive line[] = {screen_line{{{0, 0}}, {{1, 0}}, 1}};
  REQUIRE(list.append(line).ok());
  CHECK(list.append(line).error() == debug_issue::capacity);
  CHECK(list.append_screen_to(canvas).ok());
  CHECK(canvas.batch_count() == 1);
  list.clear();
  CHECK(list.size() == 0);
}
}
