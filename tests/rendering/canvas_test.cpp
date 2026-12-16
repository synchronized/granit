// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <granit/rendering/canvas.h>
#include <limits>

namespace {
using namespace granit::rendering;
TEST_CASE("Canvas 保持顺序且拒绝无效输入", "[lifecycle]") {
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
}
