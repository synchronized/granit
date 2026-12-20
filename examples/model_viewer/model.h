// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <caors/math/types.h>
#include <cstdint>
#include <vector>

namespace viewer {
struct vertex {
  float position[3], normal[3];
};
struct part {
  std::vector<vertex> vertices;
  std::vector<std::uint32_t> indices;
  std::array<float, 16> world;
  caors::vec4 color{0.64f, 0.37f, 0.18f, 1};
  float metallic = .15f, roughness = .48f;
  bool textures{};
};
std::vector<part> load(const char* path);
} // namespace viewer
