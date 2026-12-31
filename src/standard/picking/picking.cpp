// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../rendering/draw_access.h"
#include "../../rendering/draw_list_access.h"
#include "../mask.h"
#include "../skin_instance.h"
#include <algorithm>
#include <array>
#include <caors/containers/map.h>
#include <caors/containers/vector.h>
#include <cmath>
#include <granit/render_graph/graph.h>
#include <granit/standard/picking/picking.h>

namespace granit::rendering {
namespace rg = render_graph;
namespace {
using enum pick_issue;
constexpr auto format = gpu::texture_format::rgba8_unorm;
using matrix = caors::math::mat4_t<float>;
struct instance {
  caors::vec4 columns[4], id, pixel;
};
static_assert(sizeof(instance) == 96);
bool finite_matrix(const matrix& m) {
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned j = 0; j < 4; ++j)
      if (!std::isfinite(m[i][j]))
        return false;
  return true;
}
struct variant {
  std::optional<draw_pipeline_request> request;
  gpu::graphics_pipeline pipeline;
};
struct group {
  geometry source;
  joint_palette pose;
  std::optional<material> surface;
  variant* layout;
  rg::opaque_draw draw;
};
}
struct pick_request::state {
  gpu::upload_policy uploads;
  gpu::queue queue;
  caors::vector<object_id> ids;
  caors::vector<instance> records;
  caors::map<std::array<std::size_t, 10>, variant> layouts;
  caors::vector<group> groups;
  std::optional<gpu::buffer_request> pending;
  gpu::buffer buffer;
  std::optional<gpu::submission> upload, draw_submission;
  std::optional<rg::execution> execution;
  std::optional<gpu::readback> download;
  bool build(const gpu::device& d) {
    rg::builder graph;
    auto draw = graph.add_pass("pick");
    if (draw.failed())
      return false;
    auto attachment = [&](std::string_view name, gpu::texture_format f,
                          gpu::texture_usage usage) -> caors::result<rg::version, rg::issue> {
      auto texture = graph.create_texture(name, {1, 1, 1, 1, f, usage});
      if (texture.failed())
        return caors::unexpected{texture.error()};
      return graph.write(draw.value(), texture.value(), rg::write_mode::discard, {},
                         rg::coverage::full);
    };
    constexpr auto target = gpu::texture_usage::render_attachment;
    auto color = attachment("pick.id", format, target | gpu::texture_usage::copy_src);
    auto depth = attachment("pick.depth", gpu::texture_format::depth32_float, target);
    if (color.failed() || depth.failed())
      return false;
    caors::vector<rg::opaque_draw> draws;
    for (auto& g : groups) {
      g.draw.pipeline = g.layout->pipeline.ref();
      g.draw.streams[1].buffer = buffer.ref();
      draws.push_back(std::move(g.draw));
    }
    if (graph
            .record(draw.value(), std::pair{color.value(), depth.value()},
                    [draws = std::move(draws)](const auto& out, rg::recorder& r) {
                      r.draw_opaque(out.first, out.second, draws);
                    })
            .failed() ||
        graph.read_texture("pick.read", color.value()).failed())
      return false;
    auto plan = std::move(graph).compile();
    if (plan.failed())
      return false;
    execution.emplace(std::move(plan).value());
    return execution->begin(d).ok();
  }
};
pick_request::pick_request(std::unique_ptr<state> s) : state_(std::move(s)) {}
pick_request::pick_request(pick_request&&) noexcept = default;
pick_request& pick_request::operator=(pick_request&&) noexcept = default;
pick_request::~pick_request() = default;
pick_result<pick_request> pick_request::begin(const gpu::device& d, gpu::shader_library library,
                                              const draw_list& list, const matrix& vp,
                                              gpu::pixel_extent extent, pick_point point,
                                              pick_options options) {
  // 单精度像素变换须能区分相邻的半像素中心。
  if (point.x >= extent.width || point.y >= extent.height || extent.width > (1u << 23) ||
      extent.height > (1u << 23) || !finite_matrix(vp))
    return caors::unexpected{invalid_parameter};
  auto s = std::make_unique<state>();
  s->uploads = options.uploads;
  s->queue = d.default_queue();
  if (s->queue.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{device_mismatch};
  auto packets = list.packets();
  auto batches = list.batches(UINT32_MAX);
  if (batches.failed() || packets.size() > UINT32_MAX)
    return caors::unexpected{invalid_parameter};
  auto pair = detail::standard_stages(library, "pick_vertex", "canvas_solid");
  auto masked_pair = detail::standard_stages(library, "masked_pick_vertex", "masked_pick");
  caors::vector<gpu::bind_group_layout_ref> material_layouts;
  caors::vec4 pixel{float(extent.width), float(extent.height),
                    float(extent.width) - 2.f * point.x - 1.f,
                    2.f * point.y + 1.f - float(extent.height)};
  for (auto batch : batches.value()) {
    auto& packet = packets[batch.first];
    if (packet.binding.alpha() == alpha_mode::blend || packet.binding.discarded())
      continue;
    auto& part = packet.part;
    auto& mesh = part.source;
    if (!mesh.valid_for(d) || !d.contains(packet.binding.group()))
      return caors::unexpected{device_mismatch};
    auto fields = mesh.attributes();
    auto pos = std::ranges::find(fields, 0u, &vertex_attribute::location);
    bool mask = detail::sampled_mask(packet.binding);
    auto pose = detail::vertex_binding(packet);
    bool vat = packet.animation.has_value();
    auto stages = mask ? masked_pair : pair;
    if (pose.size()) {
      if (!d.contains(pose.group()))
        return caors::unexpected{device_mismatch};
      stages = mask ? detail::standard_stages(
                          library, vat ? "vat_masked_pick_vertex" : "skin_masked_pick_vertex",
                          "masked_pick")
                    : detail::standard_stages(library, vat ? "vat_pick_vertex" : "skin_pick_vertex",
                                              "canvas_solid");
    }
    auto* fs = stages.fragment;
    auto* entry = mask ? detail::mask_entry(stages)
                  : fs ? fs->reflection.find("main", gpu::shader_stage::fragment)
                       : nullptr;
    if (pos == fields.end() || pos->format != vertex_format::float3 || !entry ||
        (!mask && (!entry->bindings.empty() || !entry->members.empty())))
      return caors::unexpected{incompatible};
    const auto& source = mesh.streams()[pos->stream];
    std::array<std::size_t, 10> key{source.stride, pos->offset};
    auto raster = detail::surface_raster(packet.binding.sidedness(), packet.world);
    key[5] = static_cast<std::size_t>(raster.cull);
    key[6] = static_cast<std::size_t>(raster.front);
    gpu::bind_group_layout_ref layout{};
    std::optional<material> surface;
    auto uv = std::ranges::find(fields, 2u, &vertex_attribute::location);
    auto second = uv;
    if (mask) {
      auto needed = detail::requires_uv1(packet.binding, true);
      if (!needed)
        return caors::unexpected{incompatible};
      if (*needed)
        second = std::ranges::find(fields, 4u, &vertex_attribute::location);
      if (second == fields.end() || second->format != vertex_format::float2 || uv == fields.end() ||
          uv->format != vertex_format::float2)
        return caors::unexpected{incompatible};
      surface = packet.binding;
      layout = surface->layout();
      auto found = std::ranges::find(material_layouts, layout);
      key[2] = std::size_t(found - material_layouts.begin()) + 1;
      if (found == material_layouts.end())
        material_layouts.push_back(layout);
      key[3] = mesh.streams()[uv->stream].stride;
      key[4] = uv->offset;
      key[7] = mesh.streams()[second->stream].stride;
      key[8] = second->offset;
    }
    if (pose.size()) {
      auto found = std::ranges::find(material_layouts, pose.layout());
      key[9] = 2 * std::size_t(found - material_layouts.begin()) + (vat ? 2 : 1);
      if (found == material_layouts.end())
        material_layouts.push_back(pose.layout());
    }
    auto [it, fresh] = s->layouts.try_emplace(key);
    if (fresh) {
      gpu::vertex_stream_layout streams[5] = {{source.stride, false},
                                              {sizeof(instance), true},
                                              {static_cast<std::uint32_t>(key[3]), false},
                                              {static_cast<std::uint32_t>(key[7]), false}};
      gpu::vertex_attribute attrs[11] = {{0, 0, pos->offset, gpu::vertex_format::float3}};
      for (unsigned i = 0; i < 6; ++i)
        attrs[i + 1] = {i + 1, 1, i * 16, gpu::vertex_format::float4};
      if (mask) {
        attrs[7] = {7, 2, uv->offset, vertex_format::float2};
        attrs[8] = {8, 3, second->offset, vertex_format::float2};
      }
      unsigned ns = mask ? 4 : 2, na = mask ? 9 : 7;
      gpu::bind_group_layout_ref layouts[2]{};
      unsigned ng = 0;
      if (pose.size()) {
        if (mask)
          layouts[ng++] = layout;
        layouts[ng++] = pose.layout();
        if (!vat) {
          attrs[na++] = {9, ns, 0, vertex_format::float4};
          attrs[na++] = {10, ns, 16, vertex_format::float4};
          streams[ns++] = {32, false};
        }
      }
      auto req = detail::draw_access::prepare(
          d, surface, stages.vertex, "main", format, {gpu::compare_mode::less, true}, layout, *fs,
          *entry, {std::span(streams).first(ns), std::span(attrs).first(na)}, {},
          std::span(layouts).first(ng), {}, raster);
      if (req.failed())
        return caors::unexpected{incompatible};
      it->second.request = std::move(req).value();
    }
    rg::opaque_draw draw{};
    draw.vertices = mesh.vertex_count();
    draw.first = part.first;
    draw.count = part.count;
    draw.instances = batch.count;
    draw.streams = {{source.buffer.ref(), source.offset},
                    {{}, std::uint64_t(s->ids.size()) * sizeof(instance)}};
    if (auto* idx = mesh.indices())
      draw.indices = gpu::index_source{idx->buffer.ref(), idx->offset, idx->format};
    if (mask) {
      const auto& texcoords = mesh.streams()[uv->stream];
      draw.streams.push_back({texcoords.buffer.ref(), texcoords.offset});
      const auto& other = mesh.streams()[second->stream];
      draw.streams.push_back({other.buffer.ref(), other.offset});
      draw.inputs = rg::draw_bindings{surface->group()};
    }
    if (pose.size()) {
      if (!vat) {
        auto& skin = mesh.streams().back();
        draw.streams.push_back({skin.buffer.ref(), skin.offset});
      }
      draw.inputs = mask ? rg::draw_bindings{surface->group(), pose.group()}
                         : rg::draw_bindings{pose.group()};
    }
    s->groups.push_back({mesh, pose, std::move(surface), &it->second, std::move(draw)});
    for (auto& item : packets.subspan(batch.first, batch.count)) {
      auto clip = vp * item.world;
      if (!finite_matrix(clip))
        return caors::unexpected{invalid_parameter};
      s->ids.push_back(item.id);
      auto id = static_cast<std::uint32_t>(s->ids.size());
      instance row{};
      row.pixel = pixel;
      // 仅编码本次请求的序号。逐字节拆分，避免把对象身份转成单精度数。
      for (unsigned i = 0; i < 4; ++i) {
        row.id[i] = float((id >> (i * 8)) & 255) / 255.f;
        auto c = clip[i];
        row.columns[i] = {c.x, c.y, c.z, c.w};
      }
      if (pose.size()) {
        auto sample = detail::skin_instance(item);
        row.id = {float(id & 0xffffu), float(id >> 16), sample.x, sample.y};
        if (sample.x < 0) {
          // 把像素缩放提前乘入裁剪矩阵，为双帧采样腾出两个分量。
          for (auto& c : row.columns) {
            c.x *= pixel.x;
            c.y *= pixel.y;
            if (!std::isfinite(c.x) || !std::isfinite(c.y))
              return caors::unexpected{invalid_parameter};
          }
          row.pixel.x = sample.z;
          row.pixel.y = sample.w;
        }
      }
      s->records.push_back(row);
    }
  }
  if (!s->records.empty())
    s->pending = d.request_buffer({std::uint64_t(s->records.size()) * sizeof(instance),
                                   gpu::buffer_usage::copy_dst | gpu::buffer_usage::vertex});
  return pick_request(std::move(s));
}

std::optional<pick_result<std::optional<object_id>>> pick_request::try_take(const gpu::device& d,
                                                                            const scene& world) {
  auto fail = [&](pick_issue reason) -> pick_result<std::optional<object_id>> {
    state_.reset();
    return caors::unexpected{reason};
  };
  auto finish = [&](std::optional<object_id> hit) -> pick_result<std::optional<object_id>> {
    state_.reset();
    return hit;
  };
  if (!state_)
    return fail(consumed);
  auto& s = *state_;
  if (s.queue.check(d, gpu::queue_operation::graphics).failed())
    return fail(device_mismatch);
  if (s.ids.empty())
    return finish({});
  if (s.pending) {
    auto ready = s.pending->try_take();
    if (!ready)
      return std::nullopt;
    if (ready->failed())
      return fail(allocation_failed);
    s.buffer = std::move(*ready).value();
    s.pending.reset();
  }
  if (!s.upload) {
    auto encoder = d.create_command_encoder();
    if (encoder.failed() ||
        encoder.value()
            .upload_buffer(s.buffer.ref(), 0, std::as_bytes(std::span(s.records)))
            .failed())
      return fail(upload_failed);
    auto cmd = std::move(encoder).value().finish();
    if (cmd.failed())
      return fail(upload_failed);
    auto sent = s.queue.submit(cmd.value());
    if (sent.retry_after_poll())
      return std::nullopt;
    if (!sent.accepted())
      return fail(upload_failed);
    s.upload = sent.observer;
  }
  if (!s.execution) {
    for (auto& [key, layout] : s.layouts) {
      if (!layout.request)
        continue;
      auto ready = layout.request->try_take(d);
      if (!ready)
        return std::nullopt;
      if (ready->failed())
        return fail(allocation_failed);
      layout.pipeline = std::move(*ready).value();
      layout.request.reset();
    }
    auto done = s.upload->status();
    if (!done && s.uploads == gpu::upload_policy::completed)
      return std::nullopt;
    if (done && done->failed())
      return fail(upload_failed);
    if (!s.build(d))
      return fail(execution_failed);
  }
  if (!s.download) {
    auto ready = s.execution->poll(d);
    if (ready.failed())
      return fail(execution_failed);
    if (!ready.value())
      return std::nullopt;
    auto sent = s.execution->submit(d);
    if (sent.failed())
      return fail(execution_failed);
    if (sent.value().retry_after_poll())
      return std::nullopt;
    if (!sent.value().accepted() || !sent.value().download || !sent.value().observer)
      return fail(execution_failed);
    s.draw_submission = sent.value().observer;
    s.download = sent.value().download;
  }
  auto ready = s.download->status();
  if (!ready)
    return std::nullopt;
  if (ready->failed())
    return fail(readback_failed);
  if (s.uploads == gpu::upload_policy::queued) {
    auto complete = s.queue.reached(s.draw_submission->point());
    if (!complete)
      return fail(upload_failed);
    if (!*complete)
      return std::nullopt;
  }
  auto& data = ready->value();
  auto bytes = data.bytes.view();
  if (data.width != 1 || data.height != 1 || bytes.size() != 4)
    return fail(readback_failed);
  std::uint32_t id = 0;
  for (unsigned i = 0; i < 4; ++i)
    id |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
  if (!id)
    return finish({});
  if (id > s.ids.size())
    return fail(invalid_id);
  auto hit = s.ids[id - 1];
  if (!world.contains(hit))
    return fail(stale_object);
  return finish(hit);
}
} // namespace granit::rendering
