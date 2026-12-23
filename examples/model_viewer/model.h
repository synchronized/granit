// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/math/types.h>
#include <cstdint>
#include <memory>

namespace viewer {
struct vertex {
  float position[3], normal[3], uv[2]{}, tangent[4]{};
};
struct image {
  caors::string path;
  caors::vector<unsigned char> encoded;
};
struct pixels {
  unsigned width, height;
  std::unique_ptr<unsigned char, void (*)(void*)> data;
};
pixels decode(const image&);
caors::vector<caors::vec3> load_environment(const char* path, unsigned edge);
struct maps {
  std::shared_ptr<image> base, metal, normal, occlusion, emission;
  bool base_only() const { return base && !metal && !normal && !occlusion && !emission; }
  explicit operator bool() const { return base || metal || normal || occlusion || emission; }
};
struct part {
  caors::vector<vertex> vertices;
  caors::vector<std::uint32_t> indices;
  std::array<float, 16> world;
  caors::vec4 color{0.64f, 0.37f, 0.18f, 1};
  float metallic = .15f, roughness = .48f;
  caors::vec3 emission{};
  float normal_scale = 1, occlusion = 1;
  maps textures;
};
caors::vector<part> load(const char* path);
} // namespace viewer
