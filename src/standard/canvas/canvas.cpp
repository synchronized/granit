// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../rendering/draw_access.h"
#include "../../shared/vector_checks.h"
#include "../program.h"
#include <algorithm>
#include <array>
#include <caors/containers/vector.h>
#include <cmath>
#include <cstring>
#include <granit/standard/canvas/canvas.h>
#include <limits>
#include <string>

namespace granit::rendering {
namespace rg = render_graph;
namespace {
bool valid(canvas_rect r) {
  return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) &&
         std::isfinite(r.height) && r.width >= 0 && r.height >= 0;
}
bool textured(const canvas_state& state) { return state.image != gpu::texture_view_ref{}; }
gpu::scissor_rect pixels(canvas_rect r, canvas_viewport viewport, std::uint32_t width,
                         std::uint32_t height) {
  // 先裁到物理范围再转整数，避免负值和极大坐标回绕。
  auto edge = [&](double value, unsigned axis, double size, bool upper) {
    auto p = (value - viewport.origin[axis]) * size / viewport.extent[axis];
    return static_cast<std::uint32_t>(std::clamp(upper ? std::ceil(p) : std::floor(p), 0., size));
  };
  auto x = edge(r.x, 0, width, false), y = edge(r.y, 1, height, false);
  return {x, y, edge(double(r.x) + r.width, 0, width, true) - x,
          edge(double(r.y) + r.height, 1, height, true) - y};
}
}
material_result<void> canvas_list::append(std::span<const canvas_vertex> vertices,
                                          std::span<const std::uint32_t> indices,
                                          canvas_state style) {
  using enum material_issue;
  if (vertices.empty() || indices.empty() || indices.size() % 3 ||
      vertices.size() > UINT32_MAX - vertices_.size() ||
      indices.size() > UINT32_MAX - indices_.size() ||
      textured(style) != (style.sampler != gpu::sampler_ref{}) ||
      (style.clip && !valid(*style.clip)))
    return caors::unexpected{invalid_parameter};
  for (auto& v : vertices)
    if (!detail::finite_components(v.position) || !detail::finite_components(v.uv) ||
        !detail::finite_components(v.color, 0.f) || v.color.a > 1)
      return caors::unexpected{invalid_parameter};
  for (auto i : indices)
    if (i >= vertices.size())
      return caors::unexpected{invalid_parameter};
  if (style.clip && (!style.clip->width || !style.clip->height))
    return {};
  auto base = static_cast<std::uint32_t>(vertices_.size());
  auto first = static_cast<std::uint32_t>(indices_.size());
  auto count = static_cast<std::uint32_t>(indices.size());
  vertices_.insert(vertices_.end(), vertices.begin(), vertices.end());
  for (auto i : indices)
    indices_.push_back(base + i);
  if (!batches_.empty() && batches_.back().state == style)
    batches_.back().count += count;
  else
    batches_.push_back({style, first, count});
  return {};
}
material_result<void> canvas_list::fill_rect(canvas_rect r, caors::vec4 color, canvas_state style) {
  if (!valid(r) || r.width == 0 || r.height == 0)
    return caors::unexpected{material_issue::invalid_parameter};
  auto right = r.x + r.width, bottom = r.y + r.height;
  canvas_vertex vertices[] = {{{r.x, r.y}, {0, 0}, color},
                              {{right, r.y}, {1, 0}, color},
                              {{right, bottom}, {1, 1}, color},
                              {{r.x, bottom}, {0, 1}, color}};
  constexpr std::uint32_t indices[] = {0, 1, 2, 0, 2, 3};
  return append(vertices, indices, style);
}
void canvas_list::clear() noexcept {
  batches_.clear();
  indices_.clear();
  vertices_.clear();
}
namespace {
struct canvas_page {
  gpu::buffer buffer;
  caors::vector<canvas_vertex> vertices;
  caors::vector<std::uint32_t> indices;
  rg::pass_observer reader;
  std::optional<gpu::submission> upload;
  bool reusable() {
    if (!upload)
      return true;
    auto done = upload->status();
    if (!done || done->failed())
      return false;
    upload.reset();
    return true;
  }
  bool idle() const {
    auto last = reader.latest();
    if (!last)
      return true;
    auto result = last->status();
    return result && result->ok();
  }
};
struct atlas_binding {
  canvas_state key;
  gpu::bind_group_layout layout;
  gpu::bind_group group;
};
}
struct canvas_cache::data {
  std::array<std::shared_ptr<canvas_page>, 3> pages;
  std::shared_ptr<atlas_binding> atlas;
};
struct canvas_layer::data {
  gpu::queue queue;
  gpu::texture_format format{};
  canvas_viewport viewport;
  gpu::buffer geometry;
  std::shared_ptr<canvas_page> page;
  std::shared_ptr<atlas_binding> atlas;
  gpu::buffer_ref stream() const { return page ? page->buffer.ref() : geometry.ref(); }
  gpu::graphics_pipeline solid, image;
  caors::vector<gpu::bind_group> groups;
  caors::vector<rg::opaque_draw> draws;
  caors::vector<std::optional<canvas_rect>> clips;
};
struct canvas_request::state {
  gpu::upload_policy uploads;
  std::shared_ptr<canvas_layer::data> result = std::make_shared<canvas_layer::data>();
  gpu::shader_library library;
  canvas_list list;
  gpu::buffer_request buffer;
  std::shared_ptr<canvas_cache::data> cache;
  bool write_vertices = true, write_indices = true, prepared = false, single_atlas = false;
  std::optional<gpu::bind_group_layout_request> layout;
  gpu::bind_group_layout bindings;
  std::optional<draw_pipeline_request> solid, image;
  caors::vector<gpu::bind_group_request> groups;
  caors::vector<std::size_t> group_indices;
  std::optional<gpu::submission> upload;
};
canvas_request::canvas_request(std::unique_ptr<state> s) : state_(std::move(s)) {}
canvas_request::canvas_request(canvas_request&&) noexcept = default;
canvas_request& canvas_request::operator=(canvas_request&&) noexcept = default;
canvas_request::~canvas_request() = default;
material_result<canvas_request>
canvas_request::begin(const gpu::device& d, gpu::shader_library library, gpu::texture_format format,
                      canvas_viewport viewport, const canvas_list& list, std::size_t budget,
                      canvas_cache* cache, gpu::upload_policy uploads) {
  using enum material_issue;
  if (!detail::finite_components(viewport.origin) || !detail::finite_components(viewport.extent) ||
      viewport.extent[0] <= 0 || viewport.extent[1] <= 0 || !gpu::is_color_format(format))
    return caors::unexpected{invalid_parameter};
  if (d.default_queue().check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{device_mismatch};
  auto bytes = std::uint64_t(list.vertices_.size()) * sizeof(canvas_vertex) +
               std::uint64_t(list.indices_.size()) * 4;
  if (bytes > budget)
    return caors::unexpected{allocation_failed};
  bool sampled = false, solid = false;
  for (auto& b : list.batches_) {
    if (textured(b.state)) {
      if (!d.contains(b.state.image) || !d.contains(b.state.sampler))
        return caors::unexpected{invalid_resource};
      sampled = true;
    } else
      solid = true;
  }
  auto s = std::make_unique<state>();
  s->uploads = uploads;
  s->result->queue = d.default_queue();
  s->result->format = format;
  s->result->viewport = viewport;
  s->library = std::move(library);
  s->list = list;
  for (auto& v : s->list.vertices_) {
    for (unsigned i = 0; i < 2; ++i) {
      double ndc = 2 * (double(v.position[i]) - viewport.origin[i]) / viewport.extent[i] - 1;
      if (std::abs(ndc) > std::numeric_limits<float>::max())
        return caors::unexpected{invalid_parameter};
      v.position[i] = static_cast<float>(i ? -ndc : ndc);
    }
  }
  constexpr auto stage = gpu::shader_stage::fragment;
  constexpr gpu::binding_layout layout[] = {{0, gpu::binding_kind::texture, stage},
                                            {1, gpu::binding_kind::sampler, stage}};
  for (bool image : {false, true}) {
    if (!(image ? sampled : solid))
      continue;
    auto* shader = detail::standard_stages(s->library, "canvas_vertex",
                                           image ? "canvas_image" : "canvas_solid")
                       .fragment;
    auto* entry = shader ? shader->reflection.find("main", stage) : nullptr;
    if (!entry || entry->bindings.size() != (image ? 2u : 0u) || !entry->members.empty())
      return caors::unexpected{incompatible};
    for (auto& b : entry->bindings)
      if (b.group || b.binding > 1 || b.kind != layout[b.binding].kind || b.visibility != stage ||
          b.min_size)
        return caors::unexpected{incompatible};
  }
  if (cache && bytes) {
    if (!cache->data_)
      cache->data_ = std::make_shared<canvas_cache::data>();
    s->cache = cache->data_;
    const auto& first = list.batches_.front().state;
    s->single_atlas = sampled && !solid && std::ranges::all_of(list.batches_, [&](auto& b) {
                        return first.image == b.state.image && first.sampler == b.state.sampler;
                      });
    auto& atlas = s->cache->atlas;
    if (s->single_atlas && atlas && atlas->key.image == first.image &&
        atlas->key.sampler == first.sampler && d.contains(atlas->group.ref()))
      s->result->atlas = atlas;
    // 完全相同的页可以并发只读。局部改写必须同时满足宿主独占和 GPU 已完成。
    auto& pages = s->cache->pages;
    auto candidate = pages.end();
    for (auto it = pages.begin(); it != pages.end(); ++it) {
      auto& p = *it;
      if (!p || !p->reusable() || p->vertices.size() != list.vertices_.size() ||
          p->indices.size() != list.indices_.size() || !d.contains(p->buffer.ref()))
        continue;
      bool v = std::memcmp(p->vertices.data(), s->list.vertices_.data(),
                           p->vertices.size() * sizeof(canvas_vertex)) != 0;
      bool i = p->indices != s->list.indices_;
      if (!v && !i) {
        s->result->page = p;
        s->write_vertices = s->write_indices = false;
        break;
      }
      if (candidate == pages.end() && p.use_count() == 1 && p->idle()) {
        candidate = it;
        s->write_vertices = v;
        s->write_indices = i;
      }
    }
    // 写入前移出缓存，取消或失败的页不能再次命中旧内容。
    if (!s->result->page && candidate != pages.end())
      s->result->page = std::move(*candidate);
  }
  if (sampled && !s->result->atlas)
    s->layout = d.request_bind_group_layout(layout);
  if (bytes && !s->result->page)
    s->buffer = d.request_buffer({bytes, gpu::buffer_usage::copy_dst | gpu::buffer_usage::vertex |
                                             gpu::buffer_usage::index});
  return canvas_request(std::move(s));
}

std::optional<material_result<canvas_layer>> canvas_request::try_take(const gpu::device& d) {
  using enum material_issue;
  auto fail = [&](material_issue issue) -> material_result<canvas_layer> {
    state_.reset();
    return caors::unexpected{issue};
  };
  if (!state_)
    return fail(stale);
  auto& s = *state_;
  auto& out = *s.result;
  if (out.queue.check(d, gpu::queue_operation::graphics).failed())
    return fail(device_mismatch);
  if (s.layout) {
    auto ready = s.layout->try_take();
    if (!ready)
      return std::nullopt;
    if (ready->failed())
      return fail(allocation_failed);
    s.bindings = std::move(*ready).value();
    s.layout.reset();
    // 只查本次请求最近创建的绑定，避免交替图集反复分配，也限制大量不同纹理的查找成本。
    std::array<const canvas_state*, 8> recent{};
    for (auto& b : s.list.batches_) {
      if (!textured(b.state))
        continue;
      auto index = s.groups.size();
      const auto count = std::min(index, recent.size());
      for (std::size_t i = 1; i <= count; ++i) {
        const auto* prior = recent[(index - i) % recent.size()];
        if (prior->image == b.state.image && prior->sampler == b.state.sampler) {
          index -= i;
          break;
        }
      }
      if (index == s.groups.size()) {
        gpu::binding entries[] = {{0, b.state.image}, {1, b.state.sampler}};
        s.groups.push_back(d.request_bind_group(s.bindings.ref(), entries));
        recent[index % recent.size()] = &b.state;
      }
      s.group_indices.push_back(index);
    }
  }
  while (out.groups.size() < s.groups.size()) {
    auto ready = s.groups[out.groups.size()].try_take();
    if (!ready)
      return std::nullopt;
    if (ready->failed())
      return fail(invalid_resource);
    out.groups.push_back(std::move(*ready).value());
  }
  auto vertices = std::as_bytes(std::span(s.list.vertices_));
  if (s.single_atlas && !out.atlas) {
    out.atlas = std::make_shared<atlas_binding>();
    out.atlas->key = s.list.batches_.front().state;
    out.atlas->layout = std::move(s.bindings);
    out.atlas->group = std::move(out.groups.front());
  }
  if (!vertices.empty() && !s.prepared) {
    if (!out.page) {
      auto ready = s.buffer.try_take();
      if (!ready)
        return std::nullopt;
      if (ready->failed())
        return fail(allocation_failed);
      if (s.cache) {
        out.page = std::make_shared<canvas_page>();
        out.page->buffer = std::move(*ready).value();
      } else
        out.geometry = std::move(*ready).value();
    }
    s.prepared = true;
    static_assert(sizeof(canvas_vertex) == 32 && offsetof(canvas_vertex, position) == 0 &&
                  offsetof(canvas_vertex, uv) == 8 && offsetof(canvas_vertex, color) == 16);
    constexpr gpu::vertex_stream_layout streams[] = {{sizeof(canvas_vertex)}};
    constexpr gpu::vertex_attribute attrs[] = {{0, 0, 0, gpu::vertex_format::float2},
                                               {1, 0, 8, gpu::vertex_format::float2},
                                               {2, 0, 16, gpu::vertex_format::float4}};
    for (bool image : {false, true}) {
      if (!std::ranges::any_of(s.list.batches_,
                               [&](auto& b) { return textured(b.state) == image; }))
        continue;
      auto pair = detail::standard_stages(s.library, "canvas_vertex",
                                          image ? "canvas_image" : "canvas_solid");
      auto* fs = pair.fragment;
      auto req = detail::draw_access::prepare(
          d, {}, pair.vertex, "main", out.format, {},
          image ? (out.atlas ? out.atlas->layout.ref() : s.bindings.ref())
                : gpu::bind_group_layout_ref{},
          *fs, *fs->reflection.find("main", gpu::shader_stage::fragment), {streams, attrs},
          gpu::blend_mode::source_over);
      if (req.failed())
        return fail(req.error());
      (image ? s.image : s.solid) = std::move(req).value();
    }
  }
  if (!vertices.empty() && (s.write_vertices || s.write_indices) && !s.upload) {
    auto e = d.create_command_encoder();
    if (e.failed() ||
        (s.write_vertices && e.value().upload_buffer(out.stream(), 0, vertices).failed()) ||
        (s.write_indices && e.value()
                                .upload_buffer(out.stream(), vertices.size(),
                                               std::as_bytes(std::span(s.list.indices_)))
                                .failed()))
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
  for (bool image : {false, true}) {
    auto& p = image ? s.image : s.solid;
    if (!p)
      continue;
    auto ready = p->try_take(d);
    if (!ready)
      return std::nullopt;
    if (ready->failed())
      return fail(ready->error());
    (image ? out.image : out.solid) = std::move(*ready).value();
    p.reset();
  }
  if (s.upload) {
    auto done = s.upload->status();
    if (!done && s.uploads == gpu::upload_policy::completed)
      return std::nullopt;
    if (done && done->failed())
      return fail(upload_failed);
  }
  std::size_t group = 0;
  for (auto& b : s.list.batches_) {
    bool image = textured(b.state);
    out.draws.push_back(
        {image ? out.image.ref() : out.solid.ref(),
         image ? (out.atlas ? out.atlas->group.ref() : out.groups[s.group_indices[group++]].ref())
               : gpu::bind_group_ref{},
         static_cast<std::uint32_t>(s.list.vertices_.size()),
         {{out.stream(), 0}},
         gpu::index_source{out.stream(), vertices.size(), gpu::index_format::uint32},
         b.first,
         b.count});
    out.clips.push_back(b.state.clip);
  }
  if (s.cache) {
    if (out.atlas)
      s.cache->atlas = out.atlas;
    if (s.write_vertices || s.write_indices) {
      out.page->upload = s.upload;
      out.page->vertices = std::move(s.list.vertices_);
      out.page->indices = std::move(s.list.indices_);
      auto& pages = s.cache->pages;
      auto free = std::ranges::find(pages, nullptr);
      if (free == pages.end())
        --free;
      std::move_backward(pages.begin(), free, free + 1);
      pages.front() = out.page;
    }
  }
  canvas_layer result(std::move(s.result));
  state_.reset();
  return result;
}
canvas_layer canvas_layer::over(key<rg::version> input) const {
  canvas_layer next(data_);
  next.input_ = std::move(input);
  return next;
}
readiness canvas_layer::prepare(const feature_input& ctx) const noexcept {
  if (input_ && !ctx.inputs.get(*input_))
    return readiness::missing_input;
  if (!data_ || (!input_ && ctx.current.format != data_->format) ||
      data_->queue.check(ctx.device, gpu::queue_operation::graphics).failed())
    return readiness::unavailable;
  return readiness::ready;
}
bool canvas_layer::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  if (prepare(ctx) != readiness::ready)
    return false;
  auto width = ctx.current.width, height = ctx.current.height;
  auto name = "canvas." + std::to_string(ctx.feature_index);
  auto pass = graph.add_pass(name);
  if (pass.failed() || (data_->page && graph.observe(pass.value(), data_->page->reader).failed()))
    return false;
  std::optional<rg::version> target;
  if (input_)
    target = *ctx.inputs.get(*input_);
  else {
    auto usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
                 gpu::texture_usage::sampled;
    auto tex = graph.create_texture(name + ".color", {width, height, 1, 1, data_->format, usage});
    if (tex.failed())
      return false;
    target = tex.value();
  }
  auto out = graph.write(pass.value(), *target,
                         input_ ? rg::write_mode::preserve : rg::write_mode::discard, {},
                         rg::coverage::full);
  return out.ok() && board.put(output_, out.value()) &&
         graph
             .record(pass.value(), out.value(),
                     [data = data_, width, height](const auto& v, rg::recorder& r) {
                       caors::vector<rg::opaque_draw> draws;
                       for (std::size_t i = 0; i < data->draws.size(); ++i) {
                         auto draw = data->draws[i];
                         if (data->clips[i]) {
                           auto sc = pixels(*data->clips[i], data->viewport, width, height);
                           if (!sc.width || !sc.height)
                             continue;
                           draw.clip = sc;
                         }
                         draws.push_back(std::move(draw));
                       }
                       r.draw_layer(v, data->format, width, height, draws);
                     })
             .ok();
}
} // namespace granit::rendering
