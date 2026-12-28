// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>

namespace unlit_test::regression {
using rgba = std::array<int, 4>;
struct baseline {
  unsigned round;
  const char* name;
  int tolerance;
  rgba background, right;
  // 左侧接收面按 3×3 阴影采样中可见的光照样本数 0、1、2、3 排列。
  std::array<rgba, 4> left;
};

constexpr std::array<rgba, 4> solid(rgba color) { return {color, color, color, color}; }

// 固定 RGBA8 参考值，独立于运行时着色器、曝光函数与本次回读。
inline constexpr baseline blend{26, "blend", 1, {}, {0, 0, 64, 255}, solid({128, 64, 0, 191})};
inline constexpr baseline baselines[] = {
    // 左侧保留替换前的 sRGB 128，右侧采样 255。R = 255 × 0.8 × (0.96 × 线性基色 + 0.01)。
    {18, "direct", 1, {}, {198, 0, 64, 255}, solid({44, 0, 64, 255})},
    {19,
     "shadow",
     1,
     {},
     {198, 0, 64, 255},
     {{{0, 0, 64, 255}, {22, 0, 64, 255}, {44, 0, 64, 255}, {66, 0, 64, 255}}}},
    {22,
     "environment",
     2,
     {81, 81, 81, 255},
     {238, 1, 65, 255},
     {{{40, 1, 65, 255}, {62, 1, 65, 255}, {84, 1, 65, 255}, {106, 1, 65, 255}}}},
    blend,
    {35,
     "filmic",
     2,
     {65, 65, 65, 255},
     {142, 0, 52, 255},
     {{{31, 0, 52, 255}, {50, 0, 52, 255}, {67, 0, 52, 255}, {82, 0, 52, 255}}}},
};

struct difference {
  unsigned x, y, channel;
  int expected, actual, tolerance;
};

inline constexpr unsigned width = 32, height = 16, bytes = width * height * 4;
inline std::optional<difference> compare_frame(const baseline& ref,
                                               std::span<const std::byte, bytes> image) {
  // 两个相同轮廓分别从 (4,6) 和 (20,6) 开始。点为背景，数字为左侧采样索引。
  constexpr char mask[][9] = {"...12...", "..2003..", ".200003.", ".000000.", "00000000"};
  for (unsigned y = 0; y < height; ++y) {
    for (unsigned x = 0; x < width; ++x) {
      auto color = ref.background;
      unsigned local = x % 16;
      if (local >= 4 && local < 12 && y >= 6 && y < 11) {
        auto sample = mask[y - 6][local - 4];
        if (sample != '.')
          color = x < 16 ? ref.left[static_cast<unsigned>(sample - '0')] : ref.right;
      }
      for (unsigned c = 0; c < 4; ++c) {
        // 覆盖率和透明背景必须精确匹配，不允许以全图均值掩盖局部错误。
        int tolerance = c == 3 || color[3] == 0 ? 0 : ref.tolerance;
        int actual = std::to_integer<int>(image[(y * width + x) * 4 + c]);
        if (std::abs(actual - color[c]) > tolerance)
          return difference{x, y, c, color[c], actual, tolerance};
      }
    }
  }
  return {};
}
inline std::optional<difference> compare(const baseline& ref,
                                         std::span<const std::byte, bytes> image) {
  auto error = compare_frame(ref, image);
  if (!error || ref.round != 26 || error->channel != 3 || error->expected != 191 ||
      error->actual != 192)
    return error;
  // 两层 0.5 在 RGBA8 上合成。最终量化为 round(0.75×255) = 191；
  // 若先把两个源都量化到 128，则 round(128 + 128×127/255) = 192。
  // 第二份基准仍比较整幅图，禁止同一轮廓混用两种结果。
  auto quantized = ref;
  for (auto& rgba8 : quantized.left)
    rgba8[3] = 192;
  auto other = compare_frame(quantized, image);
  // 两份基准均失败时，报告排除最后一种可能的像素。
  if (other && other->y * width + other->x < error->y * width + error->x)
    return error;
  return other;
}
} // namespace unlit_test::regression
