// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/io/reader.h"
#include <array>
#include <caors/background/output.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/math/types.h>
#include <cstdint>
#include <granit/standard/material/surface.h>
#include <memory>
#include <span>

namespace viewer {
struct vertex {
  float position[3], normal[3], uv[2]{}, tangent[4]{};
};
struct image {
  caors::string path;
  caors::vector<unsigned char> encoded;
};
inline constexpr std::size_t file_limit = 512u << 20;
caors::vector<caors::vec3> load_environment(std::span<const std::byte> bytes, unsigned edge);
struct texture_slot {
  std::shared_ptr<image> source;
  granit::gpu::sampler_desc sampling;
  explicit operator bool() const { return bool(source); }
};
struct maps {
  texture_slot base, metal, normal, occlusion, emission;
  bool base_only() const { return base && !metal && !normal && !occlusion && !emission; }
  explicit operator bool() const { return base || metal || normal || occlusion || emission; }
};
struct part_data {
  std::array<float, 16> world;
  caors::vec4 color{0.64f, 0.37f, 0.18f, 1};
  float metallic = .15f, roughness = .48f;
  caors::vec3 emission{};
  float normal_scale = 1, occlusion = 1;
  maps textures;
  granit::rendering::alpha_mode alpha = granit::rendering::alpha_mode::opaque;
  granit::rendering::surface_sidedness sides = granit::rendering::surface_sidedness::single_sided;
  float cutoff = .5f;
  granit::rendering::surface_uvs uv;
  [[nodiscard]] auto inputs() const {
    return granit::rendering::standard_surface_layout::select_inputs(
        {bool(textures.base), bool(textures.metal), bool(textures.normal), bool(textures.occlusion),
         bool(textures.emission)});
  }
};
// 计算结果内各段不保证自然对齐。仅借用字节，不能直接转成顶点或索引指针。
struct mesh_view {
  std::shared_ptr<const caors::background::output> storage;
  std::span<const std::byte> vertices, indices, uv1;
  std::size_t vertex_count() const { return vertices.size() / sizeof(vertex); }
  std::size_t index_count() const { return indices.size() / sizeof(std::uint32_t); }
};
struct part : part_data {
  mesh_view mesh;
};
class decode_backend;
// 宿主在请求结束前保持读取器存活，退出时统一排空。成功取走部件后销毁请求。
class model_request {
  struct state;
  std::unique_ptr<state> impl;

public:
  model_request(examples::io::reader& files, decode_backend& backend, const char* path);
  ~model_request();
  std::optional<caors::vector<part>> poll();
};
} // namespace viewer
