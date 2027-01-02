// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <atomic>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/render_graph/graph.h>
#include <string>

namespace granit::render_graph::detail {
struct interval {
  std::uint64_t begin, end;
};
using region = caors::vector<interval>;
struct access {
  std::size_t resource_index, input;
  std::optional<write_mode> mode;
  region ranges;
  coverage extent;
};
struct producer {
  std::size_t pass_index, access_index;
};
struct resource {
  caors::string name;
  std::variant<gpu::buffer_desc, gpu::texture_desc> desc;
  bool transient{}, output{};
  caors::vector<producer> writers;
  std::shared_ptr<const gpu::texture> owner;
  resource(caors::string n, decltype(desc) d) : name(std::move(n)), desc(d) {}
};
struct node {
  caors::string name;
  caors::vector<access> accesses;
  mutable caors::unique_function<void(recorder&)> record;
  caors::vector<std::size_t> after;
  std::optional<pass_observer> observer;
  bool side_effect{};
  explicit node(caors::string n) : name(std::move(n)) {}
};
struct definition {
  mutable std::atomic_flag recording{};
  caors::vector<resource> resources;
  caors::vector<node> passes;
  caors::vector<binding> fixed;
};
enum class action {
  clear,
  copy,
  read,
  clear_texture,
  draw_color,
  fullscreen,
  draw_opaque,
  draw_depth,
  layer,
  read_texture
};
struct command {
  action op;
  std::size_t resource;
  buffer_range bytes{};
  std::size_t target{};
  std::uint64_t offset{};
  gpu::texture_view_desc view{};
  gpu::graphics_pipeline_ref pipeline{};
  draw_bindings inputs{};
  std::uint32_t vertices{};
  caors::vector<opaque_draw> draws{};
  gpu::attachment_load load{};
  gpu::bind_group_layout_ref layout{};
  std::array<float, 4> constants{};
  bool surface{};
  bool preserve_depth{};
  std::optional<gpu::pixel_extent> surface_size{};
  std::string_view label{};
};
struct plan {
  std::shared_ptr<const definition> source;
  caors::vector<std::size_t> schedule;
  caors::vector<std::string_view> order, culled;
  caors::vector<pass_decision> decisions;
  caors::vector<lifetime> lifetimes;
  caors::vector<dependency> edges;
};
region normalize(const resource&, access_range);
bool intersects(const region&, const region&);
void subtract(region&, const region&);
void subtract(region&, const region&, region& workspace);
} // namespace granit::render_graph::detail
