// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../rendering/draw_access.h"
#include "../../shared/vector_checks.h"
#include "../program.h"
#include <algorithm>
#include <caors/containers/vector.h>
#include <cmath>
#include <granit/standard/debug/debug_draw.h>
#include <string>

namespace granit::rendering {
namespace rg = render_graph;
namespace {
using matrix = caors::math::mat4_t<float>;
struct vertex {
  caors::vec4 clip, color;
};
bool valid(const world_point& p) {
  auto v = p.position;
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && p.color[3] <= 1 &&
         detail::finite_components(p.color, 0.f);
}
bool valid(const world_line& l) {
  return valid(l.from) && valid(l.to) && std::isfinite(l.width) && l.width > 0;
}
bool valid(const world_triangle& t) { return valid(t.a) && valid(t.b) && valid(t.c); }
bool finite(const vertex& v) { return detail::finite_components(v.clip); }
vertex project(const matrix& m, const world_point& point) {
  auto v = m * caors::vec4{point.position, 1.f};
  return {v, point.color};
}
// 在透视除法前求出线段在六个半空间中的公共参数区间，同时裁剪端点颜色。
bool clip_line(vertex& a, vertex& b) {
  auto planes = [](const caors::vec4& p) {
    double w = p[3];
    return std::array<double, 6>{w + p[0], w - p[0], w + p[1], w - p[1], p[2], w - p[2]};
  };
  auto left = planes(a.clip), right = planes(b.clip);
  double lo = 0, hi = 1;
  for (unsigned i = 0; i < 6; ++i) {
    auto x = left[i], y = right[i];
    if (x < 0 && y < 0)
      return false;
    if (x < 0)
      lo = std::max(lo, x / (x - y));
    if (y < 0)
      hi = std::min(hi, x / (x - y));
  }
  if (lo >= hi)
    return false;
  auto mix = [&](double t) {
    vertex v;
    for (unsigned i = 0; i < 4; ++i) {
      v.clip[i] = static_cast<float>(std::lerp(double(a.clip[i]), double(b.clip[i]), t));
      v.color[i] = static_cast<float>(std::lerp(double(a.color[i]), double(b.color[i]), t));
    }
    return v;
  };
  auto start = mix(lo);
  b = mix(hi);
  a = start;
  return a.clip[3] > 0 && b.clip[3] > 0;
}
struct batch {
  debug_visibility mode;
  std::uint32_t first, count;
};
struct debug_geometry {
  caors::vector<vertex> vertices;
  caors::vector<batch> batches;
  std::size_t budget;
  bool append(debug_visibility mode, std::span<const vertex> data) {
    if (data.size() > UINT32_MAX - vertices.size() ||
        data.size() + vertices.size() > budget / sizeof(vertex))
      return false;
    auto first = static_cast<std::uint32_t>(vertices.size());
    if (batches.empty() || batches.back().mode != mode)
      batches.push_back({mode, first, 0});
    vertices.insert(vertices.end(), data.begin(), data.end());
    batches.back().count += static_cast<std::uint32_t>(data.size());
    return true;
  }
  material_result<void> emit(const matrix& m, gpu::pixel_extent extent,
                             const world_primitive& cmd) {
    using enum material_issue;
    if (auto* t = std::get_if<world_triangle>(&cmd)) {
      vertex vs[] = {project(m, t->a), project(m, t->b), project(m, t->c)};
      if (!std::ranges::all_of(vs, finite))
        return caors::unexpected{invalid_parameter};
      if (!append(t->mode, vs))
        return caors::unexpected{allocation_failed};
      return {};
    }
    auto& line = std::get<world_line>(cmd);
    auto a = project(m, line.from), b = project(m, line.to);
    if (!finite(a) || !finite(b))
      return caors::unexpected{invalid_parameter};
    if (!clip_line(a, b))
      return {};
    auto delta = [&](unsigned i) {
      return double(b.clip[i]) / b.clip[3] - double(a.clip[i]) / a.clip[3];
    };
    auto x = delta(0) * extent.width, y = delta(1) * extent.height;
    auto length = std::hypot(x, y);
    if (!length)
      return {};
    // NDC 跨度为 2，半线宽换算后乘回各端点自己的 w。
    auto offset = [&](vertex v, double width) {
      auto k = width * v.clip[3] / length;
      v.clip[0] = static_cast<float>(v.clip[0] - k * y / extent.width);
      v.clip[1] = static_cast<float>(v.clip[1] + k * x / extent.height);
      return v;
    };
    auto p = offset(a, line.width), q = offset(a, -line.width), r = offset(b, -line.width),
         s = offset(b, line.width);
    vertex vs[] = {p, q, r, p, r, s};
    if (!std::ranges::all_of(vs, finite))
      return caors::unexpected{invalid_parameter};
    if (!append(line.mode, vs))
      return caors::unexpected{allocation_failed};
    return {};
  }
};
}
debug_result<void> debug_list::append(std::span<const world_primitive> commands) {
  if (commands.size() > capacity_ - size())
    return caors::unexpected{debug_issue::capacity};
  for (auto& cmd : commands)
    if (!std::visit(
            [](auto& item) {
              return (item.mode == debug_visibility::depth_test ||
                      item.mode == debug_visibility::always) &&
                     valid(item);
            },
            cmd))
      return caors::unexpected{debug_issue::invalid_parameter};
  world_.insert(world_.end(), commands.begin(), commands.end());
  return {};
}
struct debug_layer::data {
  gpu::queue queue;
  gpu::pixel_extent extent;
  gpu::texture_format format;
  gpu::buffer buffer;
  gpu::graphics_pipeline pipelines[2];
  caors::vector<rg::opaque_draw> draws;
};
struct debug_request::state {
  gpu::upload_policy uploads;
  std::shared_ptr<debug_layer::data> output = std::make_shared<debug_layer::data>();
  debug_geometry mesh{};
  std::optional<gpu::buffer_request> buffer;
  std::optional<draw_pipeline_request> pipelines[2];
  std::optional<gpu::submission> upload;
};
debug_request::debug_request(std::unique_ptr<state> s) : state_(std::move(s)) {}
debug_request::debug_request(debug_request&&) noexcept = default;
debug_request& debug_request::operator=(debug_request&&) noexcept = default;
debug_request::~debug_request() = default;
material_result<debug_request> debug_request::begin(const gpu::device& d, gpu::shader_library lib,
                                                    const debug_list& list, const matrix& m,
                                                    gpu::pixel_extent extent,
                                                    gpu::texture_format format, std::size_t budget,
                                                    gpu::upload_policy uploads) {
  using enum material_issue;
  if (!extent.width || !extent.height || !gpu::is_color_format(format))
    return caors::unexpected{invalid_parameter};
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned j = 0; j < 4; ++j)
      if (!std::isfinite(m[i][j]))
        return caors::unexpected{invalid_parameter};
  if (d.default_queue().check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{device_mismatch};
  auto s = std::make_unique<state>();
  s->uploads = uploads;
  s->mesh.budget = budget;
  for (auto& cmd : list.world_) {
    auto r = s->mesh.emit(m, extent, cmd);
    if (r.failed())
      return caors::unexpected{r.error()};
  }
  auto& out = *s->output;
  out.queue = d.default_queue();
  out.extent = extent;
  out.format = format;
  if (s->mesh.vertices.empty())
    return debug_request(std::move(s));
  auto pair = detail::standard_stages(lib, "canvas_world", "canvas_solid");
  auto* fs = pair.fragment;
  auto* entry = fs ? fs->reflection.find("main", gpu::shader_stage::fragment) : nullptr;
  if (!entry || !entry->bindings.empty() || !entry->members.empty())
    return caors::unexpected{incompatible};
  static_assert(sizeof(vertex) == 32);
  constexpr gpu::vertex_stream_layout streams[] = {{sizeof(vertex)}};
  constexpr gpu::vertex_attribute attrs[] = {{0, 0, 0, gpu::vertex_format::float4},
                                             {1, 0, 16, gpu::vertex_format::float4}};
  for (auto& b : s->mesh.batches) {
    bool always = b.mode == debug_visibility::always;
    if (s->pipelines[always])
      continue;
    auto req = detail::draw_access::prepare(
        d, {}, pair.vertex, "main", format,
        {always ? gpu::compare_mode::always : gpu::compare_mode::less_equal, false}, {}, *fs,
        *entry, {streams, attrs}, gpu::blend_mode::source_over);
    if (req.failed())
      return caors::unexpected{req.error()};
    s->pipelines[always] = std::move(req).value();
  }
  s->buffer = d.request_buffer({s->mesh.vertices.size() * sizeof(vertex),
                                gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst});
  return debug_request(std::move(s));
}

std::optional<material_result<debug_layer>> debug_request::try_take(const gpu::device& d) {
  using enum material_issue;
  auto fail = [&](material_issue issue) -> material_result<debug_layer> {
    state_.reset();
    return caors::unexpected{issue};
  };
  if (!state_)
    return fail(stale);
  auto& s = *state_;
  auto& out = *s.output;
  if (out.queue.check(d, gpu::queue_operation::graphics).failed())
    return fail(device_mismatch);
  if (s.buffer) {
    auto ready = s.buffer->try_take();
    if (!ready)
      return std::nullopt;
    if (ready->failed())
      return fail(allocation_failed);
    out.buffer = std::move(*ready).value();
    s.buffer.reset();
  }
  if (!s.mesh.vertices.empty() && !s.upload) {
    auto e = d.create_command_encoder();
    if (e.failed() ||
        e.value()
            .upload_buffer(out.buffer.ref(), 0, std::as_bytes(std::span(s.mesh.vertices)))
            .failed())
      return fail(upload_failed);
    auto cmd = std::move(e).value().finish();
    if (cmd.failed())
      return fail(upload_failed);
    auto sent = out.queue.submit(cmd.value());
    if (sent.retry_after_poll())
      return std::nullopt;
    if (!sent.accepted())
      return fail(upload_failed);
    s.upload = sent.observer;
  }
  for (unsigned i = 0; i < 2; ++i)
    if (s.pipelines[i]) {
      auto ready = s.pipelines[i]->try_take(d);
      if (!ready)
        return std::nullopt;
      if (ready->failed())
        return fail(ready->error());
      out.pipelines[i] = std::move(*ready).value();
      s.pipelines[i].reset();
    }
  if (s.upload) {
    auto done = s.upload->status();
    if (!done && s.uploads == gpu::upload_policy::completed)
      return std::nullopt;
    if (done && done->failed())
      return fail(upload_failed);
  }
  for (auto& b : s.mesh.batches)
    out.draws.push_back({out.pipelines[b.mode == debug_visibility::always].ref(),
                         {},
                         static_cast<std::uint32_t>(s.mesh.vertices.size()),
                         {{out.buffer.ref(), 0}},
                         {},
                         b.first,
                         b.count});
  debug_layer result(std::move(s.output));
  state_.reset();
  return result;
}
debug_pass debug_layer::over(key<rg::version> color, key<rg::version> depth) const {
  return debug_pass(*this, std::move(color), std::move(depth));
}
readiness debug_pass::prepare(const feature_input& ctx) const noexcept {
  if (!ctx.inputs.get(input_) || !ctx.inputs.get(z_))
    return readiness::missing_input;
  auto& data = layer_.data_;
  if (!data || ctx.current.width != data->extent.width ||
      ctx.current.height != data->extent.height ||
      data->queue.check(ctx.device, gpu::queue_operation::graphics).failed())
    return readiness::unavailable;
  return readiness::ready;
}
bool debug_pass::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  if (prepare(ctx) != readiness::ready)
    return false;
  auto p = graph.add_pass("debug.world." + std::to_string(ctx.feature_index));
  if (p.failed())
    return false;
  auto color = graph.write(p.value(), *ctx.inputs.get(input_), rg::write_mode::preserve, {},
                           rg::coverage::full);
  auto depth =
      graph.write(p.value(), *ctx.inputs.get(z_), rg::write_mode::preserve, {}, rg::coverage::full);
  if (color.failed() || depth.failed() || !board.put(output_, color.value()) ||
      !board.put(depth_, depth.value()))
    return false;
  return graph
      .record(p.value(), std::pair{color.value(), depth.value()},
              [data = layer_.data_](const auto& versions, rg::recorder& r) {
                r.draw_layer(versions.first, data->format, data->extent.width, data->extent.height,
                             data->draws, versions.second);
              })
      .ok();
}
} // namespace granit::rendering
