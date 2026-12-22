// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../rendering/draw_access.h"
#include "../program.h"
#include <algorithm>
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
  variant* layout;
  rg::opaque_draw draw;
};
bool retry(const gpu::submit_receipt& sent) {
  return sent.status == gpu::submit_status::rejected_reusable &&
         sent.issue == gpu::submit_issue::capacity;
}
}
struct pick_request::state {
  gpu::queue queue;
  caors::vector<object_id> ids;
  caors::vector<instance> records;
  caors::map<std::pair<std::uint32_t, std::uint32_t>, variant> layouts;
  caors::vector<group> groups;
  std::optional<gpu::buffer_request> pending;
  gpu::buffer buffer;
  std::optional<gpu::submission> upload;
  std::optional<rg::execution> execution;
  std::optional<gpu::readback> download;
  bool build(const gpu::device& d) {
    rg::builder graph;
    auto draw = graph.add_pass("pick");
    auto read = graph.add_pass("pick.read");
    if (draw.failed() || read.failed())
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
      g.draw.streams.back().buffer = buffer.ref();
      draws.push_back(std::move(g.draw));
    }
    if (graph
            .record(draw.value(), std::pair{color.value(), depth.value()},
                    [draws = std::move(draws)](const auto& out, rg::recorder& r) {
                      r.draw_opaque(out.first, out.second, draws);
                    })
            .failed() ||
        graph.read(read.value(), color.value()).failed() ||
        graph.side_effect(read.value()).failed() ||
        graph
            .record(read.value(), color.value(),
                    [](const auto& v, rg::recorder& r) { r.read_texture(v); })
            .failed())
      return false;
    auto frozen = std::move(graph).finish();
    if (frozen.failed())
      return false;
    auto plan = frozen.value().compile();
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
                                              gpu::pixel_extent extent, pick_point point) {
  // 单精度像素变换须能区分相邻的半像素中心。
  if (point.x >= extent.width || point.y >= extent.height || extent.width > (1u << 23) ||
      extent.height > (1u << 23) || !finite_matrix(vp))
    return caors::unexpected{invalid_parameter};
  auto s = std::make_unique<state>();
  s->queue = d.default_queue();
  if (s->queue.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{device_mismatch};
  auto packets = list.packets();
  auto batches = list.batches(UINT32_MAX);
  if (batches.failed() || packets.size() > UINT32_MAX)
    return caors::unexpected{invalid_parameter};
  auto pair = detail::standard_stages(library, "pick_vertex", "canvas_solid");
  auto* fs = pair.fragment;
  auto* entry = fs ? fs->reflection.find("main", gpu::shader_stage::fragment) : nullptr;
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
    if (pos == fields.end() || pos->format != vertex_format::float3 || !entry ||
        !entry->bindings.empty() || !entry->members.empty())
      return caors::unexpected{incompatible};
    const auto& source = mesh.streams()[pos->stream];
    auto [it, fresh] = s->layouts.try_emplace(std::pair{source.stride, pos->offset});
    if (fresh) {
      gpu::vertex_stream_layout streams[] = {{source.stride, false}, {sizeof(instance), true}};
      gpu::vertex_attribute attrs[7] = {{0, 0, pos->offset, gpu::vertex_format::float3}};
      for (unsigned i = 0; i < 6; ++i)
        attrs[i + 1] = {i + 1, 1, i * 16, gpu::vertex_format::float4};
      auto req = detail::draw_access::prepare(d, {}, pair.vertex, "main", format,
                                              {gpu::compare_mode::less, true}, {}, *fs, *entry,
                                              {streams, attrs});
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
    s->groups.push_back({mesh, &it->second, std::move(draw)});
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
    if (retry(sent))
      return std::nullopt;
    if (sent.status != gpu::submit_status::accepted)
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
    if (!done)
      return std::nullopt;
    if (done->failed())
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
    if (retry(sent.value()))
      return std::nullopt;
    if (sent.value().status != gpu::submit_status::accepted || !sent.value().download)
      return fail(execution_failed);
    s.download = sent.value().download;
  }
  auto ready = s.download->status();
  if (!ready)
    return std::nullopt;
  if (ready->failed())
    return fail(readback_failed);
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
