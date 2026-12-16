// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../packaging/gpu/image_regression.h"
#include <catch2/catch_test_macros.hpp>

namespace unlit_test::regression {
TEST_CASE("整图比较保留容差边界，报告单像素的坐标和通道", "[lifecycle]") {
  std::array<std::byte, bytes> image{};
  // 独立生成纯色帧，在最后一个像素检查正负两侧的容差与透明度。
  image.fill(std::byte{100});
  constexpr rgba gray{100, 100, 100, 100};
  constexpr baseline flat{0, "flat", 2, gray, gray, solid(gray)};
  image[bytes - 4] = std::byte{98};
  image[bytes - 3] = std::byte{102};
  CHECK_FALSE(compare(flat, image));
  image[bytes - 2] = std::byte{103};
  auto error = compare(flat, image);
  REQUIRE(error);
  CHECK(error->x == 31);
  CHECK(error->y == 15);
  CHECK(error->channel == 2);
  CHECK(error->expected == 100);
  CHECK(error->actual == 103);
  CHECK(error->tolerance == 2);
  image[bytes - 2] = std::byte{100};
  image.back() = std::byte{99};
  error = compare(flat, image);
  REQUIRE(error);
  CHECK(error->tolerance == 0);
}

TEST_CASE("整图比较拒绝透明背景残色和阴影边缘缺失", "[lifecycle]") {
  std::array<std::byte, bytes> image{};
  image[0] = std::byte{1};
  const auto& shadow = baselines[1];
  auto background = compare(shadow, image);
  REQUIRE(background);
  CHECK(background->tolerance == 0);
  image[0] = std::byte{};
  auto edge = compare(shadow, image);
  REQUIRE(edge);
  CHECK(edge->x == 7);
  CHECK(edge->y == 6);
  CHECK(edge->expected == 22);
  CHECK(edge->actual == 0);
}
} // namespace unlit_test::regression
