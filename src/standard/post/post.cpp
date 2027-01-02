// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../gpu/device_borrow.h"
#include "../../rendering/draw_access.h"
#include "../program.h"
#include <algorithm>
#include <caors/containers/string.h>
#include <cmath>
#include <granit/standard/forward/forward.h>
#include <limits>
#include <string>

namespace granit::rendering {
namespace rg = render_graph;
caors::result<float> manual_exposure::linear_scale() const noexcept {
  const auto value = std::exp2(double(compensation_ev) - double(ev100)) / 1.2;
  if (!std::isfinite(value) || value > std::numeric_limits<float>::max() ||
      value < std::numeric_limits<float>::denorm_min())
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return static_cast<float>(value);
}
struct post_filter::data {
  post_effect effect{};
  bool scalable{}, bilinear{}, filmic{};
  std::string_view shader;
  std::string_view pass;
  gpu::bind_group_layout layout;
  gpu::graphics_pipeline pipeline;
  gpu::texture_format format{};
};
bool post_filter::window_for(const gpu::device& d) const noexcept {
  return encodes_srgb() && d.contains(data_->pipeline.ref());
}
gpu::texture_format post_filter::direct_format(const post_filter& encoder) const noexcept {
  if (data_->filmic && data_->format == gpu::texture_format::rgba8_unorm &&
      encoder.encodes_srgb() && encoder.data_->filmic &&
      (encoder.data_->format == gpu::texture_format::rgba8_unorm ||
       encoder.data_->format == gpu::texture_format::bgra8_unorm))
    return encoder.data_->format;
  return gpu::texture_format::none;
}
bool post_filter::tone_for(const gpu::device& d) const noexcept {
  return data_ && data_->effect == post_effect::tone_map && d.contains(data_->pipeline.ref());
}
bool post_filter::encodes_srgb() const noexcept {
  return data_ && data_->effect == post_effect::encode_srgb;
}
struct post_request::state {
  gpu::queue queue;
  gpu::shader_library library;
  gpu::bind_group_layout_request pending;
  std::shared_ptr<post_filter::data> result = std::make_shared<post_filter::data>();
  std::optional<draw_pipeline_request> pipeline;
};
post_request::post_request(std::unique_ptr<state> s) : state_(std::move(s)) {}
post_request::post_request(post_request&&) noexcept = default;
post_request& post_request::operator=(post_request&&) noexcept = default;
post_request::~post_request() = default;
std::optional<caors::result<post_filter, material_issue>> post_request::advance_async() {
  gpu::detail::device_borrow borrow(state_ ? state_->queue : gpu::queue{});
  return try_take(borrow.get());
}

void post_request::watch(gpu::detail::notification* waiter) noexcept {
  if (state_->pipeline)
    detail::draw_access::watch(*state_->pipeline, waiter);
  else
    gpu::detail::async_access::attach(state_->pending, waiter);
}

material_result<post_request> post_request::begin(const gpu::device& d, gpu::shader_library library,
                                                  post_effect effect, gpu::texture_format format) {
  std::string_view shader;
  switch (effect) {
  case post_effect::tone_map:
    shader = "filmic";
    break;
  case post_effect::fxaa:
    shader = "fxaa";
    break;
  case post_effect::encode_srgb:
    shader = "encode_srgb";
    break;
  default:
    return caors::unexpected{material_issue::invalid_parameter};
  }
  constexpr auto stage = gpu::shader_stage::fragment;
  constexpr gpu::binding_layout layout[] = {{0, gpu::binding_kind::texture, stage},
                                            {1, gpu::binding_kind::uniform_buffer, stage, 16}};
  auto pair = detail::standard_stages(library, "fullscreen", shader);
  auto* fs = pair.fragment;
  auto* entry = fs ? fs->reflection.find("main", stage) : nullptr;
  if (!entry || entry->bindings.size() != 2 || entry->members.size() != 1 ||
      !gpu::is_color_format(format) || !pair.vertex ||
      d.default_queue().check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::incompatible};
  for (auto field : layout) {
    auto it = std::ranges::find(entry->bindings, field.binding, &gpu::shader_binding::binding);
    if (it == entry->bindings.end() || it->group || it->kind != field.kind ||
        it->min_size != field.min_size || it->visibility != stage)
      return caors::unexpected{material_issue::incompatible};
  }
  auto& m = entry->members.front();
  if (m.group || m.binding != 1 || m.offset || m.count != 1 || m.size != 16 || m.alignment != 16 ||
      m.stride != 16)
    return caors::unexpected{material_issue::incompatible};
  auto s = std::make_unique<state>();
  s->queue = d.default_queue();
  s->result->scalable = entry->specialize("granit_surface_scale", 1).has_value();
  s->result->bilinear = entry->specialize("granit_surface_bilinear", 1).has_value();
  s->result->filmic = entry
                          ->specialize(effect == post_effect::tone_map ? "granit_standard_filmic"
                                                                       : "granit_surface_filmic",
                                       1)
                          .has_value();
  s->library = std::move(library);
  s->pending = d.request_bind_group_layout(layout);
  s->result->format = format;
  s->result->effect = effect;
  s->result->shader = shader;
  s->result->pass = effect == post_effect::tone_map ? "tone_map" : shader;
  return post_request(std::move(s));
}
std::optional<material_result<post_filter>> post_request::try_take(const gpu::device& d) {
  auto fail = [&](material_issue error) -> material_result<post_filter> {
    state_.reset();
    return caors::unexpected{error};
  };
  if (!state_)
    return fail(material_issue::stale);
  auto& s = *state_;
  if (s.queue.check(d, gpu::queue_operation::graphics).failed())
    return fail(material_issue::device_mismatch);
  if (!s.pipeline) {
    auto layout = s.pending.try_take();
    if (!layout)
      return std::nullopt;
    if (layout->failed())
      return fail(material_issue::allocation_failed);
    s.result->layout = std::move(*layout).value();
    auto pair = detail::standard_stages(s.library, "fullscreen", s.result->shader);
    auto* fs = pair.fragment;
    auto request = detail::draw_access::prepare(
        d, {}, pair.vertex, "main", s.result->format, {}, s.result->layout.ref(), *fs,
        *fs->reflection.find("main", gpu::shader_stage::fragment));
    if (request.failed())
      return fail(request.error());
    s.pipeline = std::move(request).value();
  }
  auto ready = s.pipeline->try_take(d);
  if (!ready)
    return std::nullopt;
  if (ready->failed())
    return fail(ready->error());
  s.result->pipeline = std::move(*ready).value();
  post_filter output(std::move(s.result));
  state_.reset();
  return output;
}
material_result<post_pass> post_filter::apply(key<rg::version> input,
                                              std::optional<manual_exposure> exposure) const {
  if (!data_ || (data_->effect == post_effect::tone_map) != exposure.has_value())
    return caors::unexpected{material_issue::invalid_parameter};
  if (!exposure)
    return post_pass(*this, std::move(input), 1);
  auto scale = exposure->linear_scale();
  if (scale.failed())
    return caors::unexpected{material_issue::invalid_parameter};
  return post_pass(*this, std::move(input), scale.value());
}
material_result<surface_pass> post_filter::to_surface(key<rg::version> input,
                                                      std::optional<gpu::pixel_extent> output,
                                                      surface_filter filter) const {
  if (!encodes_srgb() || filter > surface_filter::bilinear ||
      (!output && filter != surface_filter::nearest) ||
      (output && (!output->width || !output->height)))
    return caors::unexpected{material_issue::invalid_parameter};
  if (output && (!data_->scalable || (filter == surface_filter::bilinear && !data_->bilinear)))
    return caors::unexpected{material_issue::incompatible};
  surface_pass result(*this, std::move(input), output);
  result.filter_ = filter;
  return result;
}
material_result<surface_pass> forward_recipe::to_surface(const post_filter& encode) const {
  if (direct_)
    return caors::unexpected{material_issue::incompatible};
  if (!encode.encodes_srgb() || !encode.data_->filmic || !mapping_ || mapping_->output_ != color ||
      mapping_->input_ != hdr || !mapping_->mapper_.data_->filmic ||
      mapping_->mapper_.data_->format != gpu::texture_format::rgba8_unorm)
    return encode.to_surface(color);
  surface_pass output(encode, mapping_->input_, {});
  output.exposure_ = mapping_->scale_;
  return output;
}
readiness surface_pass::prepare(const feature_input& ctx) const noexcept {
  if (!ctx.inputs.get(input_))
    return readiness::missing_input;
  return ctx.device.contains(mapper_.data_->pipeline.ref()) ? readiness::ready
                                                            : readiness::unavailable;
}
bool surface_pass::build(const feature_input& ctx, blackboard&, rg::builder& graph) const {
  auto* src = ctx.inputs.get(input_);
  auto pass = graph.add_pass("encode_surface");
  if (!src || pass.failed() || graph.read(pass.value(), *src).failed() ||
      graph.side_effect(pass.value()).failed())
    return false;
  std::array<float, 4> size{float(ctx.current.width), float(ctx.current.height), 0, exposure_};
  if (output_) {
    size[2] = (filter_ == surface_filter::bilinear ? -size[0] : size[0]) / float(output_->width);
    size[3] = size[1] / float(output_->height);
  }
  return graph
      .record(pass.value(), *src,
              [data = mapper_.data_, size, output = output_](const auto& v, rg::recorder& r) {
                r.draw_to_surface(v, data->pipeline.ref(), data->layout.ref(), size, output);
              })
      .ok();
}
readiness post_pass::prepare(const feature_input& ctx) const noexcept {
  if (!ctx.inputs.get(input_))
    return readiness::missing_input;
  return (mapper_.data_->effect != post_effect::tone_map ||
          ctx.current.format == gpu::texture_format::rgba16_float) &&
                 ctx.device.contains(mapper_.data_->pipeline.ref())
             ? readiness::ready
             : readiness::unavailable;
}
bool post_pass::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  auto* source = ctx.inputs.get(input_);
  if (!source)
    return false;
  auto data = mapper_.data_;
  auto pass = graph.add_pass(data->pass);
  auto usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
               gpu::texture_usage::sampled;
  auto target =
      graph.create_texture(caors::string(data->pass) + ".color",
                           {ctx.current.width, ctx.current.height, 1, 1, data->format, usage});
  if (pass.failed() || target.failed() || graph.read(pass.value(), *source).failed())
    return false;
  auto out =
      graph.write(pass.value(), target.value(), rg::write_mode::discard, {}, rg::coverage::full);
  std::array<float, 4> settings{scale_, 0, 0, 0};
  if (data->effect != post_effect::tone_map)
    settings = {float(ctx.current.width), float(ctx.current.height), 0, 0};
  return out.ok() && board.put(output_, out.value()) &&
         graph
             .record(pass.value(), std::pair{*source, out.value()},
                     [data, settings](const auto& versions, rg::recorder& r) {
                       r.draw_fullscreen(versions.first, versions.second, data->pipeline.ref(),
                                         data->layout.ref(), settings);
                     })
             .ok();
}
} // namespace granit::rendering
