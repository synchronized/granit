// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <granit/rendering/opaque.h>
#include <string>
namespace granit::rendering {
namespace rg = render_graph;
struct forward_opaque::data {
  gpu::queue queue;
  gpu::texture_format format{};
  key<rg::version> color, depth;
  std::vector<material> materials;
  std::vector<gpu::bind_group> groups;
  std::vector<gpu::graphics_pipeline> pipelines;
  std::vector<rg::opaque_draw> draws;
};
namespace {
constexpr std::size_t light_bytes = forward_lighting::rows * sizeof(float4);
static_assert(light_bytes == 1040);
constexpr auto fragment_stage = gpu::shader_stage::fragment;
constexpr gpu::binding_layout lit_layout[] = {
    {0, gpu::binding_kind::uniform_buffer, fragment_stage, 48},
    {1, gpu::binding_kind::uniform_buffer, fragment_stage, light_bytes}};
bool compatible(const gpu::reflected_entry& entry) {
  if (entry.bindings.size() != 2 || entry.members.size() != 4)
    return false;
  for (auto& expected : lit_layout) {
    auto b = std::ranges::find(entry.bindings, expected.binding, &gpu::shader_binding::binding);
    if (b == entry.bindings.end() || b->group || b->kind != expected.kind ||
        b->visibility != fragment_stage || b->min_size != expected.min_size)
      return false;
  }
  for (auto& m : entry.members) {
    if (m.size != 16 || m.alignment != 16 || m.group)
      return false;
    if (m.binding == 1) {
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
    std::string vertex, entry;
  };
  std::vector<vertex_source> vertices;
  forward_lighting lights;
  gpu::shader_library library;
  const gpu::shader_artifact* shader;
  const gpu::reflected_entry* entry;
  gpu::bind_group_layout_request layout_request;
  gpu::buffer_request buffer_request;
  gpu::bind_group_layout layout;
  gpu::buffer buffer;
  std::optional<gpu::submission> upload;
  std::vector<gpu::bind_group_request> groups;
  lighting_job(const gpu::device& d, const forward_lighting& l, gpu::shader_library lib,
               const gpu::shader_artifact* fs, const gpu::reflected_entry* info)
      : lights(l), library(std::move(lib)), shader(fs), entry(info),
        layout_request(d.request_bind_group_layout(lit_layout)),
        buffer_request(d.request_buffer(
            {light_bytes, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst})) {}
};
material_result<opaque_request>
opaque_request::begin_lit(const gpu::device& d, std::span<const opaque_item> items,
                          gpu::texture_format format, const forward_lighting& lights,
                          gpu::shader_library library, std::string_view fragment,
                          std::string_view entry) {
  auto* shader = library.find(fragment, gpu::target_shader_format());
  auto* info = shader ? shader->reflection.find(entry, fragment_stage) : nullptr;
  if (!info || !compatible(*info) || d.binding_limits().max_uniform_binding_size < light_bytes)
    return caors::unexpected{material_issue::incompatible};
  auto result = begin(d, {}, format);
  if (result.failed() || items.empty())
    return result;
  auto& out = result.value();
  auto& data = *out.data_;
  for (auto& item : items) {
    if (!d.contains(item.surface.group()))
      return caors::unexpected{material_issue::device_mismatch};
    if (!standard_surface::matches(item.surface.definition()) || !item.vertices ||
        item.vertices % 3)
      return caors::unexpected{material_issue::incompatible};
  }
  out.lighting_ = std::make_shared<lighting_job>(d, lights, std::move(library), shader, info);
  for (auto& item : items) {
    out.lighting_->vertices.push_back(
        {item.library, std::string(item.vertex), std::string(item.entry)});
    data.materials.push_back(item.surface);
    data.draws.push_back({{}, {}, item.vertices});
  }
  return result;
}
material_result<bool> opaque_request::prepare_lighting(const gpu::device& d) {
  auto& job = *lighting_;
  if (job.layout.empty()) {
    auto result = job.layout_request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.layout = std::move(*result).value();
  }
  if (job.buffer.empty()) {
    auto result = job.buffer_request.try_take();
    if (!result)
      return false;
    if (result->failed())
      return caors::unexpected{material_issue::allocation_failed};
    job.buffer = std::move(*result).value();
  }
  if (!job.upload) {
    auto encoder = d.create_command_encoder();
    if (encoder.failed() ||
        encoder.value()
            .upload_buffer(job.buffer.ref(), 0, std::as_bytes(job.lights.values()))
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
      auto& m = data_->materials[i];
      auto& vs = job.vertices[i];
      gpu::binding entries[] = {{0, m.parameters(), 0, 48}, {1, job.buffer.ref(), 0, light_bytes}};
      job.groups.push_back(d.request_bind_group(job.layout.ref(), entries));
      auto request = draw_pipeline_request::prepare(d, m, vs.library, vs.vertex, vs.entry,
                                                    data_->format, {gpu::compare_mode::less, true},
                                                    job.layout.ref(), *job.shader, *job.entry);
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
  if (format > gpu::texture_format::bgra8_unorm ||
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
    auto request =
        draw_pipeline_request::begin(device, item.surface, item.library, item.vertex, item.entry,
                                     format, {gpu::compare_mode::less, true});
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
key<rg::version> forward_opaque::color() const noexcept { return data_->color; }
key<rg::version> forward_opaque::depth() const noexcept { return data_->depth; }
readiness forward_opaque::prepare(const feature_input& input) const noexcept {
  return input.current.format == data_->format &&
                 data_->queue.check(input.device, gpu::queue_operation::graphics).ok()
             ? readiness::ready
             : readiness::unavailable;
}
bool forward_opaque::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  auto pass = graph.add_pass("opaque");
  if (pass.failed())
    return false;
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
                  gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src);
  auto z = output("opaque.depth", gpu::texture_format::depth32_float,
                  gpu::texture_usage::render_attachment);
  if (c.failed() || z.failed() || !board.put(color(), c.value()) || !board.put(depth(), z.value()))
    return false;
  return graph
      .record(pass.value(), std::pair{c.value(), z.value()},
              [data = data_](const auto& outputs, rg::recorder& r) {
                r.draw_opaque(outputs.first, outputs.second, data->draws);
              })
      .ok();
}
} // namespace granit::rendering
