// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <cmath>
#include <granit/standard/forward/forward.h>

namespace granit::rendering {
struct forward_renderer::config {
  gpu::queue queue;
  gpu::shader_library library;
  post_filter tone;
  environment_light environment;
};

struct forward_view_state::state {
  struct work {
    draw_list draws;
    forward_lighting lighting;
    caors::math::mat4_t<float> vp;
    manual_exposure exposure;
    opaque_request sky;
    std::optional<opaque_request> scene;
    std::optional<forward_opaque> background;
  };
  std::shared_ptr<const forward_renderer::config> owner;
  shadow_cache cache;
  std::optional<work> pending;
};

forward_view_state::forward_view_state() = default;
forward_view_state::~forward_view_state() = default;
forward_view_state::forward_view_state(forward_view_state&&) noexcept = default;
forward_view_state& forward_view_state::operator=(forward_view_state&&) noexcept = default;
void forward_view_state::invalidate() noexcept { data_.reset(); }

material_result<forward_renderer> forward_renderer::create(const gpu::device& d,
                                                           gpu::shader_library library,
                                                           post_filter tone,
                                                           environment_light environment) {
  if (!environment.map.view_ || !d.contains(environment.map.view_->ref()))
    return caors::unexpected{material_issue::device_mismatch};
  if (!tone.tone_for(d))
    return caors::unexpected{material_issue::incompatible};
  return forward_renderer(std::make_shared<config>(
      config{d.default_queue(), std::move(library), std::move(tone), std::move(environment)}));
}

material_result<void> forward_renderer::begin(const gpu::device& d, forward_view_state& state,
                                              const forward_input& input) const {
  if (!data_ || data_->queue.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::device_mismatch};
  if (state.data_ && state.data_->pending)
    return caors::unexpected{material_issue::not_ready};
  if (state.data_ && state.data_->owner != data_)
    return caors::unexpected{material_issue::incompatible};
  const auto& scene = input.scene_view;
  const auto& visible = scene.objects();
  if (!visible.source() || input.exposure.linear_scale().failed())
    return caors::unexpected{material_issue::invalid_parameter};
  const auto& c = scene.viewpoint();
  const auto area = scene.area();
  // 对称阴影包围体要覆盖移轴后较宽的一侧，投影物仍从完整快照中选取。
  const float aspect =
      float(area.width) / float(area.height) * (1.f + std::abs(c.horizontal_shift));
  const shadow_camera coverage{
      c.eye,           c.forward,      c.up,           aspect,
      c.near_distance, c.far_distance, c.vertical_fov, c.orthographic_height};
  light lights[]{input.sun};
  auto lighting = forward_lighting::pack(c.eye, lights);
  auto plan = shadow_plan::directional(*visible.source(), coverage, input.sun, input.shadows);
  if (lighting.failed() || plan.failed())
    return caors::unexpected{material_issue::invalid_parameter};
  auto list = draw_list::collect(d, visible);
  if (list.failed())
    return caors::unexpected{material_issue::incompatible};
  auto sky = opaque_request::begin_sky(d, gpu::texture_format::rgba16_float,
                                       scene.inverse_view_projection(), data_->library,
                                       data_->environment);
  if (sky.failed())
    return caors::unexpected{sky.error()};
  if (!state.data_)
    state.data_ = std::make_unique<forward_view_state::state>();
  auto& s = *state.data_;
  auto shadow = s.cache.begin(d, plan.value(), data_->library);
  if (shadow.failed()) {
    state.invalidate();
    return caors::unexpected{shadow.error()};
  }
  s.owner = data_;
  s.pending.emplace(forward_view_state::state::work{std::move(list).value(),
                                                    lighting.value(),
                                                    scene.view_projection(),
                                                    input.exposure,
                                                    std::move(sky).value(),
                                                    {},
                                                    {}});
  return {};
}

std::optional<material_result<forward_recipe>> forward_view_state::try_take(const gpu::device& d) {
  if (!data_ || !data_->pending)
    return material_result<forward_recipe>{caors::unexpected{material_issue::stale}};
  auto& s = *data_;
  auto& c = *s.owner;
  if (c.queue.check(d, gpu::queue_operation::graphics).failed())
    return material_result<forward_recipe>{caors::unexpected{material_issue::device_mismatch}};
  auto& w = *s.pending;
  auto fail = [&](material_issue issue) -> material_result<forward_recipe> {
    s.pending.reset();
    return caors::unexpected{issue};
  };
  // 阴影与天空独立准备。每个请求的终态只读取一次，等待期间不保留调用方视图。
  if (!w.scene) {
    auto maps = s.cache.poll(d);
    if (!maps)
      return {};
    if (maps->failed())
      return fail(maps->error());
    auto scene = opaque_request::begin_environment_scene(
        d, w.draws, gpu::texture_format::rgba16_float, w.lighting, w.vp, c.library, c.environment,
        &maps->value());
    if (scene.failed())
      return fail(scene.error());
    w.scene.emplace(std::move(scene).value());
  }
  if (!w.background) {
    auto sky = w.sky.try_take(d);
    if (!sky)
      return {};
    if (sky->failed())
      return fail(sky->error());
    w.background.emplace(std::move(*sky).value());
  }
  auto scene = w.scene->try_take(d);
  if (!scene)
    return {};
  if (scene->failed())
    return fail(scene->error());
  auto combined = scene->value().with_sky(d, *w.background);
  if (combined.failed())
    return fail(combined.error());
  auto recipe = forward_recipe::compose(combined.value(), c.tone, w.exposure);
  s.pending.reset();
  return recipe;
}
} // namespace granit::rendering
