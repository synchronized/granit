// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "viewer_decoder.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stb_image.h>

namespace viewer_decoder {
namespace {
float to_linear(float value) {
  return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f);
}
float to_srgb(float value) {
  return value <= .0031308f ? value * 12.92f : 1.055f * std::pow(value, 1.f / 2.4f) - .055f;
}
// 用目标尺寸作为分母计算覆盖权重，奇数边中间的纹素按面积分给相邻像素。
void reduce(const unsigned char* src, shape from, unsigned char* dst, usage kind) {
  static const auto linear = [] {
    std::array<float, 256> table{};
    for (unsigned i = 0; i < table.size(); ++i)
      table[i] = to_linear(float(i) / 255.f);
    return table;
  }();
  const auto [w, h] = from.next();
  const float area = float(from.width * from.height);
  for (unsigned y = 0; y < h; ++y) {
    unsigned top = y * from.height, bottom = top + from.height;
    for (unsigned x = 0; x < w; ++x) {
      unsigned left = x * from.width, right = left + from.width;
      float sum[4]{};
      for (unsigned j = top / h; j * h < bottom; ++j) {
        auto dy = std::min(bottom, (j + 1) * h) - std::max(top, j * h);
        for (unsigned i = left / w; i * w < right; ++i) {
          auto dx = std::min(right, (i + 1) * w) - std::max(left, i * w);
          auto pixel = src + (j * from.width + i) * 4;
          auto weight = float(dx * dy) / area;
          for (unsigned c = 0; c < 4; ++c)
            sum[c] += weight *
                      (kind == usage::color && c < 3 ? linear[pixel[c]] : float(pixel[c]) / 255.f);
        }
      }
      if (kind == usage::normal) {
        float length2 = 0;
        for (unsigned c = 0; c < 3; ++c) {
          sum[c] = sum[c] * 2 - 1;
          length2 += sum[c] * sum[c];
        }
        // 将量化误差范围内的相消向量视作平坦法线。
        float length = std::sqrt(length2);
        for (unsigned c = 0; c < 3; ++c)
          sum[c] = .5f + .5f * (length > .007f ? sum[c] / length : float(c == 2));
      }
      for (unsigned c = 0; c < 4; ++c) {
        float value = kind == usage::color && c < 3 ? to_srgb(sum[c]) : sum[c];
        *dst++ = static_cast<unsigned char>(std::clamp(value, 0.f, 1.f) * 255.f + .5f);
      }
    }
  }
}

template <bool File>
caors::result<bg::owned_bytes, std::uint32_t> run(std::span<const std::byte> input,
                                                  std::size_t limit) noexcept {
  if (input.size() < 2 || std::to_integer<unsigned>(input.back()) > 7)
    return caors::unexpected<std::uint32_t>{invalid_request};
  unsigned mask = std::to_integer<unsigned>(input.back());
  input = input.first(input.size() - 1);
  int w{}, h{};
  unsigned char* raw{};
  if constexpr (File) {
    if (input.back() != std::byte{})
      return caors::unexpected<std::uint32_t>{invalid_request};
    raw = stbi_load(reinterpret_cast<const char*>(input.data()), &w, &h, nullptr, 4);
  } else {
    raw = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(input.data()),
                                static_cast<int>(input.size()), &w, &h, nullptr, 4);
  }
  if (!raw)
    return caors::unexpected<std::uint32_t>{decode_failed};
  caors::unique_ptr<std::byte> data{reinterpret_cast<std::byte*>(raw),
                                    {nullptr, [](void*, void* p) noexcept { stbi_image_free(p); }}};
  const shape dimensions{static_cast<unsigned>(w), static_cast<unsigned>(h)};
  if (!dimensions.valid())
    return caors::unexpected<std::uint32_t>{invalid_shape};
  if (dimensions.payload(mask) + sizeof(header) > limit)
    return caors::unexpected<std::uint32_t>{invalid_request};
  auto size = dimensions.payload(mask);
  header info{dimensions, 0};
  if (size > dimensions.size()) {
    auto start = std::chrono::steady_clock::now();
    auto* bytes = static_cast<unsigned char*>(std::malloc(size));
    if (!bytes)
      return caors::unexpected<std::uint32_t>{allocation_failed};
    std::memcpy(bytes, raw, dimensions.size());
    data = caors::unique_ptr<std::byte>{reinterpret_cast<std::byte*>(bytes),
                                        {nullptr, [](void*, void* p) noexcept { std::free(p); }}};
    auto* dst = bytes + dimensions.size();
    for (auto kind : channels) {
      if (!(mask & bit(kind)))
        continue;
      auto* src = bytes;
      for (auto s = dimensions; s.levels() > 1; s = s.next()) {
        reduce(src, s, dst, kind);
        src = dst;
        dst += s.next().size();
      }
    }
    auto elapsed = std::chrono::steady_clock::now() - start;
    info.mip_us = static_cast<std::uint32_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
  }
  return bg::owned_bytes::adopt(std::move(data), size, size,
                                std::bit_cast<std::array<std::byte, sizeof(header)>>(info));
}
}
constinit const module::bindings module::implementations =
#if CAORS_PLATFORM_WEB
    module::implement(module::bind<decode>(run<false>));
#else
    module::implement(module::bind<decode>(run<false>), module::bind<file>(run<true>));
#endif
} // namespace viewer_decoder
