// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../rendering/draw_access.h"
#include "../../rendering/draw_list_access.h"
#include "../program.h"
#include <algorithm>
#include <bit>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <cmath>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
#include <string>
namespace granit::rendering {
namespace rg = render_graph;
struct forward_opaque::data {
  gpu::queue queue;
  gpu::texture_format format{};
  key<rg::version> color, depth;
  std::optional<shadow_maps> shadows;
  std::optional<environment_light> environment;
  bool sky{};
  std::shared_ptr<const data> foreground, background;
  caors::vector<material> materials;
  caors::vector<geometry> meshes;
  gpu::buffer instances;
  caors::vector<gpu::bind_group> groups;
  caors::vector<gpu::graphics_pipeline> pipelines;
  caors::vector<rg::opaque_draw> draws;
};
namespace {
constexpr std::size_t light_bytes = forward_lighting::rows * sizeof(caors::vec4);
static_assert(light_bytes == 1040);
constexpr auto fragment_stage = gpu::shader_stage::fragment;
constexpr gpu::binding_layout lit_layout[] = {
    {0, gpu::binding_kind::uniform_buffer, fragment_stage, 48},
    {1, gpu::binding_kind::uniform_buffer, fragment_stage, light_bytes}};
constexpr gpu::binding_layout shadow_layout[] = {
    lit_layout[0],
    lit_layout[1],
    {2, gpu::binding_kind::uniform_buffer, fragment_stage, 320},
    {3, gpu::binding_kind::texture_2d, fragment_stage},
    {4, gpu::binding_kind::texture_2d, fragment_stage},
    {5, gpu::binding_kind::texture_2d, fragment_stage},
    {6, gpu::binding_kind::texture_2d, fragment_stage}};
constexpr gpu::binding_layout env_layout[] = {
    {7, gpu::binding_kind::uniform_buffer, fragment_stage, 96},
    {8, gpu::binding_kind::texture_2d, fragment_stage}};
bool compatible(const gpu::reflected_entry& entry, std::span<const gpu::binding_layout> layout) {
  if (entry.bindings.size() != layout.size() || entry.members.size() != (layout.size() == 2   ? 4u
                                                                         : layout.size() == 9 ? 6u
                                                                                              : 5u))
    return false;
  for (auto& expected : layout) {
    auto b = std::ranges::find(entry.bindings, expected.binding, &gpu::shader_binding::binding);
    if (b == entry.bindings.end() || b->group || b->kind != expected.kind ||
        b->visibility != fragment_stage || b->min_size != expected.min_size)
      return false;
  }
  for (auto& m : entry.members) {
    if (m.size != 16 || m.alignment != 16 || m.group)
      return false;
    if (m.binding == 7) {
      if ((layout.size() != 4 && layout.size() != 9) || m.offset || m.count != 6 || m.stride != 16)
        return false;
    } else if (m.binding == 2) {
      if (layout.size() < 7 || m.offset || m.count != 20 || m.stride != 16)
        return false;
    } else if (m.binding == 1) {
      if (m.offset || m.count != forward_lighting::rows || m.stride != 16)
        return false;
    } else {
      if (m.binding || m.count != 1 || m.stride)
        return false;
      if (!((m.name == "base_color" && m.offset == 0) ||
            (m.name == "emission_metallic" && m.offset == 16) ||
            (m.name == "surface_factors" && m.offset == 32)))
        return false;
    }
  }
  return true;
}
}
struct opaque_request::lighting_job {
  struct vertex_source {
    gpu::shader_library library;
    caors::string vertex, entry;
    caors::vector<gpu::vertex_stream_layout> streams{};
    caors::vector<gpu::vertex_attribute> fields{};
  };
  caors::vector<vertex_source> vertices;
  caors::vector<caors::vec4> transforms;
  std::optional<gpu::buffer_request> instance_request;
  std::optional<forward_lighting> lights;
  std::optional<shadow_maps> maps;
  std::array<caors::vec4, 20> constants{};
  gpu::buffer_request shadow_request;
  gpu::buffer shadow_buffer;
  std::array<caors::vec4, 6> environment_rows{};
  gpu::buffer_request env_request;
  gpu::buffer env_buffer;
  gpu::shader_library library;
  const gpu::shader_artifact* shader;
  const gpu::reflected_entry* entry;
  const gpu::shader_artifact* paired_vertex{};
  const gpu::shader_artifact* blend_vertex{};
  const gpu::shader_artifact* blended{};
  const gpu::reflected_entry* blend_entry{};
  gpu::bind_group_layout_request layout_request;
  gpu::buffer_request buffer_request;
  gpu::bind_group_layout layout;
  gpu::buffer buffer;
  std::optional<gpu::submission> upload;
  caors::vector<gpu::bind_group_request> groups;
  lighting_job(const gpu::device& d, const forward_lighting* l, gpu::shader_library lib,
               const gpu::shader_artifact* fs, const gpu::reflected_entry* info,
               std::span<const gpu::binding_layout> bindings, const shadow_maps* images,
               std::uint32_t index)
      : library(std::move(lib)), shader(fs), entry(info) {
    if (!bindings.empty())
      layout_request = d.request_bind_group_layout(bindings);
    if (!l)
      return;
    lights = *l;
    auto usage = gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst;
    buffer_request = d.request_buffer({light_bytes, usage});
    if (images) {
      maps = *images;
      constants = images->data_->rows;
      constants[19][0] = float(index);
      shadow_request = d.request_buffer({sizeof(constants), usage});
    }
  }
};
material_result<opaque_request>
opaque_request::begin_lit(const gpu::device& d, std::span<const opaque_item> items,
                          gpu::texture_format format, const forward_lighting& lights,
                          gpu::shader_library library, std::string_view fragment,
                          std::string_view entry) {
  return start(d, items, format, &lights, std::move(library), fragment, entry, nullptr, 0);
}
material_result<opaque_request>
opaque_request::start(const gpu::device& d, std::span<const opaque_item> items,
                      gpu::texture_format format, const forward_lighting* lights,
                      gpu::shader_library library, std::string_view fragment,
                      std::string_view entry, const shadow_maps* images, std::uint32_t index,
                      const environment_light* env) {
  if (images) {
    if (!images->data_ || !lights || index >= forward_lighting::capacity ||
        float(index) >= lights->values()[0][3])
      return caors::unexpected{material_issue::invalid_parameter};
    auto& map = *images->data_;
    auto rows = lights->values();
    if (map.source != rows[1 + 4 * index] || map.direction != rows[2 + 4 * index] ||
        map.cone != rows[4 + 4 * index])
      return caors::unexpected{material_issue::incompatible};
    for (auto& image : map.views)
      if (!d.contains(image.ref()))
        return caors::unexpected{material_issue::device_mismatch};
  }
  bool sky = env && !lights;
  caors::vector<gpu::binding_layout> layout;
  if (images)
    layout.assign(std::begin(shadow_layout), std::end(shadow_layout));
  else if (lights)
    layout.assign(std::begin(lit_layout), std::end(lit_layout));
  if (env) {
    if (!env->map.view_ || !d.contains(env->map.view_->ref()))
      return caors::unexpected{material_issue::device_mismatch};
    if (!(env->lux >= 0 && env->multiplier >= 0) || !std::isfinite(env->rotation_radians) ||
        !std::isfinite(env->lux * env->multiplier) || env->lux * env->multiplier > 1e20f)
      return caors::unexpected{material_issue::invalid_parameter};
    layout.insert(layout.end(), std::begin(env_layout), std::end(env_layout));
  }
  std::span<const gpu::binding_layout> bindings = layout;

  std::string_view vertex = sky ? "sky_vertex" : (items.empty() ? "mesh" : items.front().vertex);
  auto pair = detail::standard_stages(library, vertex, fragment);
  auto* shader = pair.fragment;
  if (library.has_programs()) {
    for (auto& item : items)
      if (item.vertex != vertex ||
          detail::standard_stages(item.library, vertex, fragment).vertex != pair.vertex)
        return caors::unexpected{material_issue::incompatible};
  } else if (std::ranges::any_of(items, [](auto& item) { return item.library.has_programs(); }))
    return caors::unexpected{material_issue::incompatible};
  auto* info = shader ? shader->reflection.find(entry, fragment_stage) : nullptr;
  if (!info)
    return caors::unexpected{material_issue::incompatible};
  if (sky) {
    if (info->bindings.size() != 2 || info->members.size() != 1)
      return caors::unexpected{material_issue::incompatible};
    auto& m = info->members.front();
    if (m.group || m.binding != 7 || m.offset || m.size != 16 || m.alignment != 16 ||
        m.count != 6 || m.stride != 16)
      return caors::unexpected{material_issue::incompatible};
    for (auto& field : env_layout) {
      auto it = std::ranges::find(info->bindings, field.binding, &gpu::shader_binding::binding);
      if (it == info->bindings.end() || it->group || it->min_size != field.min_size ||
          it->kind != field.kind || it->visibility != field.visibility)
        return caors::unexpected{material_issue::incompatible};
    }
  } else if (lights ? (!compatible(*info, bindings) ||
                       d.binding_limits().max_uniform_binding_size < light_bytes)
                    : (!info->bindings.empty() || !info->members.empty()))
    return caors::unexpected{material_issue::incompatible};
  auto result = begin(d, {}, format);
  if (result.failed() || (items.empty() && !sky))
    return result;
  auto& out = result.value();
  auto& data = *out.data_;
  if (images)
    data.shadows = *images;
  for (auto& item : items) {
    if (!d.contains(item.surface.group()))
      return caors::unexpected{material_issue::device_mismatch};
    if (!standard_surface::matches(item.surface.definition()) || !item.vertices ||
        item.vertices % 3)
      return caors::unexpected{material_issue::incompatible};
  }
  out.lighting_ = std::make_shared<lighting_job>(d, lights, std::move(library), shader, info,
                                                 bindings, images, index);
  if (env) {
    data.environment = *env;
    data.sky = sky;
    auto& job = *out.lighting_;
    auto n = env->map.edge_;
    job.environment_rows[0] = {float(n), env->lux * env->multiplier,
                               std::cos(env->rotation_radians), std::sin(env->rotation_radians)};
    job.environment_rows[1][0] = float(std::bit_width(n) - 1);
    job.env_request = d.request_buffer(
        {sizeof(job.environment_rows), gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
    if (sky) {
      job.vertices.push_back({job.library, "sky_vertex", "main"});
      data.draws.push_back({{}, {}, 3});
    }
  }
  if (lights && std::ranges::any_of(
                    items, [](auto& item) { return item.surface.alpha() == alpha_mode::blend; })) {
    auto& job = *out.lighting_;
    auto blended = detail::standard_stages(job.library, vertex, caors::string(fragment) + "_blend");
    job.blend_vertex = blended.vertex;
    job.blended = blended.fragment;
    job.blend_entry = job.blended ? job.blended->reflection.find(entry, fragment_stage) : nullptr;
    if (!job.blend_entry || !compatible(*job.blend_entry, bindings))
      return caors::unexpected{material_issue::incompatible};
  }
  out.lighting_->paired_vertex = pair.vertex;
  for (auto& item : items) {
    out.lighting_->vertices.push_back(
        {item.library, caors::string(item.vertex), caors::string(item.entry)});
    data.materials.push_back(item.surface);
    data.draws.push_back({{}, {}, item.vertices});
  }
  return result;
}
material_result<opaque_request>
opaque_request::begin_scene(const gpu::device& d, const draw_list& list, gpu::texture_format format,
                            const forward_lighting& lights, const caors::math::mat4_t<float>& vp,
                            gpu::shader_library library, std::string_view vertex,
                            std::string_view fragment, std::size_t budget) {
  return scene_impl(d, list, format, &lights, vp, std::move(library), vertex, fragment, budget,
                    nullptr, 0);
}
material_result<opaque_request> opaque_request::begin_shadowed_scene(
    const gpu::device& d, const draw_list& list, gpu::texture_format format,
    const forward_lighting& lights, const caors::math::mat4_t<float>& vp,
    gpu::shader_library library, const shadow_maps& maps, std::uint32_t index, std::size_t budget) {
  return scene_impl(d, list, format, &lights, vp, std::move(library), "mesh", "shadowed", budget,
                    &maps, index);
}
material_result<opaque_request> opaque_request::begin_environment_scene(
    const gpu::device& d, const draw_list& list, gpu::texture_format format,
    const forward_lighting& lights, const caors::math::mat4_t<float>& vp,
    gpu::shader_library library, const environment_light& env, const shadow_maps* images,
    std::uint32_t index, std::size_t budget) {
  return scene_impl(d, list, format, &lights, vp, std::move(library), "mesh",
                    images ? "shadow_ibl" : "ibl", budget, images, index, &env);
}
material_result<opaque_request> opaque_request::begin_sky(const gpu::device& d,
                                                          gpu::texture_format format,
                                                          const caors::math::mat4_t<float>& vp,
                                                          gpu::shader_library library,
                                                          const environment_light& env) {
  caors::math::mat4_t<float> inv{0.f};
  if (!caors::math::try_inverse(vp, inv))
    return caors::unexpected{material_issue::invalid_parameter};
  auto result = start(d, {}, format, nullptr, std::move(library), "sky", "main", nullptr, 0, &env);
  if (result.ok())
    for (int c = 0; c < 4; ++c) {
      auto v = inv[c];
      if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || !std::isfinite(v.w))
        return caors::unexpected{material_issue::invalid_parameter};
      result.value().lighting_->environment_rows[2 + std::size_t(c)] = {v.x, v.y, v.z, v.w};
    }
  return result;
}
material_result<opaque_request>
opaque_request::scene_impl(const gpu::device& d, const draw_list& list, gpu::texture_format format,
                           const forward_lighting* lights, const caors::math::mat4_t<float>& vp,
                           gpu::shader_library library, std::string_view vertex,
                           std::string_view fragment, std::size_t budget, const shadow_maps* images,
                           std::uint32_t index, const environment_light* env) {
  constexpr std::uint32_t stride = 128;
  auto packets = list.packets();
  if (packets.size() > budget / stride)
    return caors::unexpected{material_issue::allocation_failed};
  // 保留不透明包的原顺序，只对混合部分进行稳定的从远到近排序。
  std::optional<draw_list> ordered;
  auto transparent = [](const draw_packet& p) { return p.binding.alpha() == alpha_mode::blend; };
  if (lights && std::ranges::any_of(packets, transparent)) {
    ordered = list;
    auto& all = detail::draw_list_access::packets(*ordered);
    auto first =
        std::stable_partition(all.begin(), all.end(), [&](auto& p) { return !transparent(p); });
    auto depth = [&](const draw_packet& p) {
      auto v = vp * caors::math::vec4{p.center.x, p.center.y, p.center.z, 1};
      return v.w > 0 ? double(v.z) / v.w : 0.;
    };
    for (auto it = first; it != all.end(); ++it)
      if (!std::isfinite(depth(*it)))
        return caors::unexpected{material_issue::invalid_parameter};
    std::stable_sort(first, all.end(), [&](auto& a, auto& b) { return depth(a) > depth(b); });
    packets = ordered->packets();
  }
  auto batches = (ordered ? *ordered : list).batches(UINT32_MAX);
  if (batches.failed())
    return caors::unexpected{material_issue::incompatible};
  caors::vector<opaque_item> items;
  for (auto batch : batches.value()) {
    auto& packet = packets[batch.first];
    auto& mesh = packet.part.source;
    if (!mesh.valid_for(d))
      return caors::unexpected{material_issue::device_mismatch};
    if (mesh.streams().size() > 7)
      return caors::unexpected{material_issue::incompatible};
    unsigned mask = 0;
    for (auto& a : mesh.attributes()) {
      if (a.location >= 8)
        return caors::unexpected{material_issue::incompatible};
      if (a.location < 2 && a.format == vertex_format::float3)
        mask |= 1u << a.location;
    }
    if (mask != 3)
      return caors::unexpected{material_issue::incompatible};
    items.push_back({packet.binding, library, vertex, "main", packet.part.count});
  }
  auto result = start(d, items, format, lights, library, fragment, "main", images, index, env);
  if (result.failed() || packets.empty())
    return result;
  auto& out = result.value();
  auto& job = *out.lighting_;
  job.transforms.reserve(packets.size() * 8);
  // 每条记录按列写出，避免将宿主矩阵私有布局暴露给着色器。
  for (auto& packet : packets) {
    auto& w = packet.world;
    if (w[0][3] != 0 || w[1][3] != 0 || w[2][3] != 0 || w[3][3] != 1)
      return caors::unexpected{material_issue::incompatible};
    auto clip = vp * w;
    for (auto& matrix : {w, clip})
      for (int col = 0; col < 4; ++col) {
        auto v = matrix[col];
        if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
            !std::isfinite(v.w))
          return caors::unexpected{material_issue::incompatible};
        job.transforms.push_back({v.x, v.y, v.z, v.w});
      }
  }
  for (std::size_t i = 0; i < items.size(); ++i) {
    auto batch = batches.value()[i];
    auto& part = packets[batch.first].part;
    auto& mesh = part.source;
    out.data_->meshes.push_back(mesh);
    auto& draw = out.data_->draws[i];
    auto& vs = job.vertices[i];
    vs.fields.assign(mesh.attributes().begin(), mesh.attributes().end());
    for (auto& stream : mesh.streams()) {
      vs.streams.push_back({stream.stride, false});
      draw.streams.push_back({stream.buffer.ref(), stream.offset});
    }
    auto slot = static_cast<std::uint32_t>(vs.streams.size());
    vs.streams.push_back({stride, true});
    for (unsigned col = 0; col < 8; ++col)
      vs.fields.push_back({8 + col, slot, 16 * col, vertex_format::float4});
    draw.streams.push_back({{}, batch.first * stride});
    if (auto* idx = mesh.indices())
      draw.indices = gpu::index_source{idx->buffer.ref(), idx->offset, idx->format};
    draw.vertices = mesh.vertex_count();
    draw.first = part.first;
    draw.count = part.count;
    draw.instances = batch.count;
  }
  job.instance_request = d.request_buffer(
      {packets.size() * stride, gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst});
  return result;
}
material_result<bool> opaque_request::prepare_lighting(const gpu::device& d) {
  auto& job = *lighting_;
  if ((job.lights || data_->sky) && job.layout.empty()) {
    auto result = job.layout_request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.layout = std::move(*result).value();
  }
  if (job.lights && job.buffer.empty()) {
    auto result = job.buffer_request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.buffer = std::move(*result).value();
  }
  if (job.maps && job.shadow_buffer.empty()) {
    auto ready = job.shadow_request.try_take();
    if (!ready)
      return false;
    if (ready->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.shadow_buffer = std::move(*ready).value();
  }
  if (data_->environment && job.env_buffer.empty()) {
    auto result = job.env_request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.env_buffer = std::move(*result).value();
  }
  if (job.instance_request) {
    auto result = job.instance_request->try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    data_->instances = std::move(*result).value();
    for (auto& draw : data_->draws)
      draw.streams.back().buffer = data_->instances.ref();
    job.instance_request.reset();
  }
  if (!job.upload) {
    auto encoder = d.create_command_encoder();
    if (encoder.failed() ||
        (job.lights && encoder.value()
                           .upload_buffer(job.buffer.ref(), 0, std::as_bytes(job.lights->values()))
                           .failed()) ||
        (job.maps &&
         encoder.value()
             .upload_buffer(job.shadow_buffer.ref(), 0, std::as_bytes(std::span(job.constants)))
             .failed()))
      return caors::unexpected{material_issue::upload_failed};
    if (data_->environment &&
        encoder.value()
            .upload_buffer(job.env_buffer.ref(), 0, std::as_bytes(std::span(job.environment_rows)))
            .failed())
      return caors::unexpected{material_issue::upload_failed};
    if (!job.transforms.empty() &&
        encoder.value()
            .upload_buffer(data_->instances.ref(), 0, std::as_bytes(std::span(job.transforms)))
            .failed())
      return caors::unexpected{material_issue::upload_failed};
    auto cmd = std::move(encoder).value().finish();
    if (cmd.failed())
      return caors::unexpected{material_issue::upload_failed};
    auto sent = data_->queue.submit(cmd.value());
    if (sent.status == gpu::submit_status::rejected_reusable &&
        sent.issue == gpu::submit_issue::capacity)
      return false;
    if (sent.status != gpu::submit_status::accepted)
      return caors::unexpected{material_issue::upload_failed};
    job.upload = sent.observer;
    // 各绘制共享同一份光照上传，已发布材质不因相机或灯光变化重新打包。
    for (std::size_t i = 0; i < job.vertices.size(); ++i) {
      std::optional<material> m;
      if (!data_->sky)
        m = data_->materials[i];
      auto& vs = job.vertices[i];
      if (job.lights || data_->sky) {
        caors::vector<gpu::binding> entries;
        if (job.lights)
          entries = {{0, detail::draw_access::parameters(*m), 0, 48},
                     {1, job.buffer.ref(), 0, light_bytes}};
        if (job.maps) {
          entries.emplace_back(2, job.shadow_buffer.ref(), 0, sizeof(job.constants));
          auto& views = job.maps->data_->views;
          for (unsigned j = 0; j < 4; ++j)
            entries.emplace_back(3 + j, views[j < views.size() ? j : 0].ref());
        }
        if (data_->environment) {
          entries.emplace_back(7, job.env_buffer.ref(), 0, sizeof(job.environment_rows));
          entries.emplace_back(8, data_->environment->map.view_->ref());
        }
        job.groups.push_back(d.request_bind_group(job.layout.ref(), entries));
      }
      bool blend = job.lights && m && m->alpha() == alpha_mode::blend;
      auto request = detail::draw_access::prepare(
          d, m,
          job.library.has_programs() ? (blend ? job.blend_vertex : job.paired_vertex)
                                     : vs.library.find(vs.vertex),
          vs.entry, data_->format, {gpu::compare_mode::less, !data_->sky && !blend},
          job.layout.ref(), blend ? *job.blended : *job.shader,
          blend ? *job.blend_entry : *job.entry, {vs.streams, vs.fields},
          blend ? gpu::blend_mode::source_over : gpu::blend_mode::replace);
      if (request.failed())
        return caors::unexpected{request.error()};
      requests_.push_back(std::move(request).value());
    }
  }
  auto done = job.upload->status();
  if (!done)
    return false;
  if (done->failed())
    return caors::unexpected{material_issue::upload_failed};
  while (data_->groups.size() < job.groups.size()) {
    auto i = data_->groups.size();
    auto group = job.groups[i].try_take();
    if (!group)
      return false;
    if (group->failed())
      return caors::unexpected{material_issue::invalid_resource};
    data_->draws[i].inputs = group->value().ref();
    data_->groups.push_back(std::move(*group).value());
  }
  return true;
}
material_result<opaque_request> opaque_request::begin(const gpu::device& device,
                                                      std::span<const opaque_item> items,
                                                      gpu::texture_format format) {
  if (!gpu::is_color_format(format) ||
      device.default_queue().check(device, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::incompatible};
  opaque_request result;
  result.data_ = std::make_shared<forward_opaque::data>();
  auto& data = *result.data_;
  data.format = format;
  data.queue = device.default_queue();
  data.pipelines.reserve(items.size());
  for (auto& item : items) {
    if (!standard_surface::matches(item.surface.definition()) || !item.vertices ||
        item.vertices % 3)
      return caors::unexpected{material_issue::incompatible};
    const gpu::depth_state depth{gpu::compare_mode::less, true};
    const bool paired = !item.library && item.vertex.empty() && item.entry == "main";
    auto request = paired ? draw_pipeline_request::begin(device, item.surface, format, depth)
                          : draw_pipeline_request::begin(device, item.surface, item.library,
                                                         item.vertex, item.entry, format, depth);
    if (request.failed())
      return caors::unexpected{request.error()};
    result.requests_.push_back(std::move(request).value());
    data.materials.push_back(item.surface);
    data.draws.push_back({{}, item.surface.group(), item.vertices});
  }
  return result;
}
std::optional<material_result<forward_opaque>> opaque_request::try_take(const gpu::device& d) {
  if (!data_)
    return caors::unexpected{material_issue::stale};
  if (data_->queue.check(d, gpu::queue_operation::graphics).failed()) {
    lighting_.reset();
    requests_.clear();
    data_.reset();
    return caors::unexpected{material_issue::device_mismatch};
  }
  if (lighting_) {
    auto ready = prepare_lighting(d);
    if (ready.failed()) {
      lighting_.reset();
      requests_.clear();
      data_.reset();
      return caors::unexpected{ready.error()};
    }
    if (!ready.value())
      return std::nullopt;
    lighting_.reset();
  }
  while (data_->pipelines.size() < requests_.size()) {
    auto i = data_->pipelines.size();
    auto pipeline = requests_[i].try_take(d);
    if (!pipeline)
      return std::nullopt;
    if (pipeline->failed()) {
      requests_.clear();
      data_.reset();
      return caors::unexpected{pipeline->error()};
    }
    data_->draws[i].pipeline = pipeline->value().ref();
    data_->pipelines.push_back(std::move(*pipeline).value());
  }
  requests_.clear();
  return forward_opaque(std::move(data_));
}
material_result<forward_opaque> forward_opaque::with_sky(const gpu::device& d,
                                                         const forward_opaque& sky) const {
  if (!data_ || !sky.data_ || data_->sky || data_->background || !sky.data_->sky ||
      data_->format != sky.data_->format)
    return caors::unexpected{material_issue::incompatible};
  if (data_->queue.check(d, gpu::queue_operation::graphics).failed() ||
      sky.data_->queue.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::device_mismatch};
  if (data_->environment) {
    auto& a = *data_->environment;
    auto& b = *sky.data_->environment;
    if (a.map.view_ != b.map.view_ || a.lux != b.lux || a.multiplier != b.multiplier ||
        a.rotation_radians != b.rotation_radians)
      return caors::unexpected{material_issue::incompatible};
  }
  auto result = std::make_shared<data>();
  result->queue = data_->queue;
  result->format = data_->format;
  result->foreground = data_;
  result->background = sky.data_;
  result->shadows = data_->shadows;
  result->draws = sky.data_->draws;
  result->draws.insert(result->draws.end(), data_->draws.begin(), data_->draws.end());
  return forward_opaque(std::move(result));
}
key<rg::version> forward_opaque::color() const noexcept { return data_->color; }
key<rg::version> forward_opaque::depth() const noexcept { return data_->depth; }
material_result<forward_recipe> forward_recipe::compose(const forward_opaque& scene,
                                                        const post_filter& tone,
                                                        manual_exposure exposure,
                                                        std::span<const post_filter> filters) {
  if (!scene.data_ || scene.data_->format != gpu::texture_format::rgba16_float)
    return caors::unexpected{material_issue::incompatible};
  auto mapped = tone.apply(scene.color(), exposure);
  if (mapped.failed())
    return caors::unexpected{mapped.error()};
  forward_recipe recipe{{}, scene.color(), scene.depth(), mapped.value().color()};
  auto add = [&](const auto& feature) {
    recipe.definition.add(requirement::required, [feature](const gpu::device&) { return feature; });
  };
  if (scene.data_->shadows)
    add(*scene.data_->shadows);
  add(scene);
  add(mapped.value());
  for (std::size_t i = 0; i < filters.size(); ++i) {
    if (filters[i].encodes_srgb() && i + 1 != filters.size())
      return caors::unexpected{material_issue::incompatible};
    auto next = filters[i].apply(recipe.color);
    if (next.failed())
      return caors::unexpected{next.error()};
    recipe.color = next.value().color();
    add(next.value());
  }
  return recipe;
}
readiness forward_opaque::prepare(const feature_input& input) const noexcept {
  if (data_->shadows && !input.inputs.get(data_->shadows->data_->output))
    return readiness::missing_input;
  return input.current.format == data_->format &&
                 data_->queue.check(input.device, gpu::queue_operation::graphics).ok()
             ? readiness::ready
             : readiness::unavailable;
}
bool forward_opaque::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  auto pass = graph.add_pass("opaque");
  if (pass.failed())
    return false;
  if (data_->shadows) {
    auto* versions = board.get(data_->shadows->data_->output);
    if (!versions)
      return false;
    for (auto v : *versions)
      if (graph.read(pass.value(), v).failed())
        return false;
  }
  auto output = [&](std::string_view name, gpu::texture_format format,
                    gpu::texture_usage usage) -> caors::result<rg::version, rg::issue> {
    auto target =
        graph.create_texture(name, {ctx.current.width, ctx.current.height, 1, 1, format, usage});
    if (target.failed())
      return caors::unexpected{target.error()};
    return graph.write(pass.value(), target.value(), rg::write_mode::discard, {},
                       rg::coverage::full);
  };
  auto c = output("opaque.color", data_->format,
                  gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
                      gpu::texture_usage::sampled);
  auto z = output("opaque.depth", gpu::texture_format::depth32_float,
                  gpu::texture_usage::render_attachment);
  if (c.failed() || z.failed() || !board.put(color(), c.value()) || !board.put(depth(), z.value()))
    return false;
  return record(graph, pass.value(), c.value(), z.value());
}
bool forward_opaque::record(rg::builder& graph, rg::pass pass, rg::version color_output,
                            rg::version depth_output) const {
  return graph
      .record(pass, std::pair{color_output, depth_output},
              [data = data_](const auto& outputs, rg::recorder& r) {
                r.draw_opaque(outputs.first, outputs.second, data->draws);
              })
      .ok();
}
} // namespace granit::rendering
