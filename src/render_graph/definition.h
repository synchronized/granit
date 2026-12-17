// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <atomic>
#include <granit/render_graph/graph.h>
#include <string>

namespace granit::render_graph::detail {
struct interval {
  std::uint64_t begin, end;
};
using region = std::vector<interval>;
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
  std::string name;
  std::variant<gpu::buffer_desc, gpu::texture_desc> desc;
  bool transient{}, output{};
  std::vector<producer> writers;
  std::shared_ptr<const gpu::texture> owner;
  resource(std::string n, decltype(desc) d) : name(std::move(n)), desc(d) {}
};
struct node {
  std::string name;
  std::vector<access> accesses;
  mutable caors::unique_function<void(recorder&)> record;
  std::vector<std::size_t> after;
  std::optional<pass_observer> observer;
  bool side_effect{};
  explicit node(std::string n) : name(std::move(n)) {}
};
struct definition {
  mutable std::atomic_flag recording{};
  std::vector<resource> resources;
  std::vector<node> passes;
  std::vector<binding> fixed;
};
enum class action {
  clear,
  copy,
  read,
  clear_texture,
  draw_color,
  fullscreen,
  draw_opaque,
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
  gpu::bind_group_ref inputs{};
  std::uint32_t vertices{};
  std::vector<opaque_draw> draws{};
  gpu::attachment_load load{};
  gpu::bind_group_layout_ref layout{};
  std::array<float, 4> constants{};
  bool surface{};
  std::string_view label{};
};
struct plan {
  std::shared_ptr<const definition> source;
  std::vector<std::size_t> schedule;
  std::vector<std::string_view> order, culled;
  std::vector<pass_decision> decisions;
  std::vector<lifetime> lifetimes;
  std::vector<dependency> edges;
};
region normalize(const resource&, access_range);
bool intersects(const region&, const region&);
void subtract(region&, const region&);
} // namespace granit::render_graph::detail
