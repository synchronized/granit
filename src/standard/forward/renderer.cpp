// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../gpu/device_borrow.h"
#include "../../shared/cpu_profile.h"
#include "../program.h"
#include "../shader_programs.h"
#include "../shadow/caster_list.h"
#include <algorithm>
#include <cmath>
#include <granit/standard/forward/forward.h>

namespace granit::rendering {
namespace {
// 只在创建协调器时检查归档。旧版、裁剪库或自定义库可能只提供编码深度程序。
bool supports_depth_shadows(const gpu::device& d, const gpu::shader_library& library) {
  if (!library.has_programs() || d.binding_limits().max_bindings_per_group < 11)
    return false;
  auto caps = d.query_format(gpu::texture_format::depth32_float);
  if (caps.failed() || !caps->comparison)
    return false;
  for (auto pair : granit::detail::standard_program::programs) {
    auto name = pair.fragment;
    if (name == "cast" || name == "masked_cast") {
      if (detail::standard_stages(library, pair.vertex, name).fragment &&
          !detail::standard_stages(library, pair.vertex,
                                   name == "cast" ? "depth_cast" : "masked_depth_cast")
               .fragment)
        return false;
    } else if (auto pos = name.find("shadow_ibl");
               pos != std::string_view::npos &&
               detail::standard_stages(library, pair.vertex, name).fragment) {
      caors::string depth(name);
      depth.replace(pos, 10, "depth_ibl");
      if (!detail::standard_stages(library, pair.vertex, depth).fragment)
        return false;
    }
  }
  return detail::standard_stages(library, "mesh", "depth_cast").fragment &&
         detail::standard_stages(library, "mesh", "depth_ibl").fragment;
}
}
struct forward_renderer::config {
  gpu::queue queue;
  gpu::shader_library library;
  post_filter tone;
  environment_light environment;
  bool depth_shadows;
  forward_options options;
  bool direct;
};

struct forward_view_state::state {
  struct work {
    std::shared_ptr<const draw_list> draws;
    forward_lighting lighting;
    caors::math::mat4_t<float> vp;
    manual_exposure exposure;
    opaque_request sky;
    std::optional<opaque_request> scene;
    std::optional<forward_opaque> background, foreground;
    bool uploaded{}, shadows_ready{};
    forward_path surface{};
    std::optional<post_filter> window{};
    gpu::texture_format target{gpu::texture_format::rgba16_float};
  };
  std::shared_ptr<const forward_renderer::config> owner;
  shadow_cache cache;
  std::uint32_t checked_resolution{};
  bool depth_only{};
  detail::forward_pool sky_pool, scene_pool;
  std::array<detail::forward_pool, 4> shadow_pools;
  caors::vector<draw_batch> batches, ordered;
  std::optional<work> pending;
  request::slot* waiter{};
  ~state();
};

// 票据和视图状态均位于稳定地址。任何一端先退出都断开关联。
struct forward_view_state::request::slot {
  state* current{};
  gpu::detail::notification* node{};
  material_issue issue{material_issue::stale};
  ~slot() {
    if (current)
      current->waiter = nullptr;
  }
};
forward_view_state::state::~state() {
  if (!waiter)
    return;
  auto* node = waiter->node;
  if (node)
    forward_view_state::watch(*this, *node, false);
  waiter->current = nullptr;
  waiter->node = nullptr;
  if (node)
    node->publish(node);
}
forward_view_state::request::request(state* s) : slot_(std::make_unique<slot>()) {
  if (!s || !s->pending)
    return;
  if (s->waiter) {
    slot_->issue = material_issue::not_ready;
    return;
  }
  slot_->current = s;
  s->waiter = slot_.get();
}
forward_view_state::request::~request() = default;
forward_view_state::request::request(request&&) noexcept = default;
forward_view_state::request& forward_view_state::request::operator=(request&&) noexcept = default;
forward_view_state::request forward_view_state::wait() & { return request(data_.get()); }
void forward_view_state::watch(state& s, gpu::detail::notification& node, bool attach) noexcept {
  auto& w = *s.pending;
  if (w.scene && !w.foreground && (!w.uploaded || s.cache.views_ready()))
    w.scene->watch(node, attach);
  else if (!w.shadows_ready)
    s.cache.watch(node, attach);
  else
    w.sky.watch(node, attach);
}
void forward_view_state::request::watch(gpu::detail::notification& node, bool attach) noexcept {
  if (auto* s = slot_->current) {
    slot_->node = attach ? &node : nullptr;
    forward_view_state::watch(*s, node, attach);
  }
}
std::optional<material_result<forward_recipe>> forward_view_state::request::advance_async() {
  if (!slot_ || !slot_->current)
    return material_result<forward_recipe>{
        caors::unexpected{slot_ ? slot_->issue : material_issue::stale}};
  auto& s = *slot_->current;
  gpu::detail::device_borrow borrow(s.owner->queue);
  return forward_view_state::advance(s, borrow.get());
}

forward_view_state::forward_view_state() = default;
forward_view_state::~forward_view_state() = default;
forward_view_state::forward_view_state(forward_view_state&&) noexcept = default;
forward_view_state& forward_view_state::operator=(forward_view_state&&) noexcept = default;
void forward_view_state::invalidate() noexcept { data_.reset(); }

material_result<forward_renderer>
forward_renderer::create(const gpu::device& d, gpu::shader_library library, post_filter tone,
                         environment_light environment, forward_options options) {
  const auto opaque_depth_step = options.opaque_depth_step;
  if (!std::isfinite(opaque_depth_step) || opaque_depth_step < 0)
    return caors::unexpected{material_issue::invalid_parameter};
  if (!environment.map.data_ || !d.contains(environment.map.data_->view.ref()))
    return caors::unexpected{material_issue::device_mismatch};
  if (!tone.tone_for(d))
    return caors::unexpected{material_issue::incompatible};
  const bool native = supports_depth_shadows(d, library);
  // 创建时检查已提供的变体，旧归档保留中间颜色。
  bool direct = native && environment.sampling == environment_sampling::prefiltered;
  if (direct)
    for (auto pair : granit::detail::standard_program::programs) {
      if (pair.fragment != "sky" && pair.fragment.find("ibl") == std::string_view::npos)
        continue;
      auto stage = detail::standard_stages(library, pair.vertex, pair.fragment);
      if (!stage.fragment)
        continue;
      auto* entry = stage.fragment->reflection.find("main", gpu::shader_stage::fragment);
      if (!entry || !entry->specialize("granit_direct_surface", 1)) {
        direct = false;
        break;
      }
    }
  return forward_renderer(
      std::make_shared<config>(config{d.default_queue(), std::move(library), std::move(tone),
                                      std::move(environment), native, options, direct}));
}

material_result<void> forward_renderer::begin(const gpu::device& d, forward_view_state& state,
                                              const forward_input& input) const {
  if (!data_ || data_->queue.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::device_mismatch};
  if (state.data_ && state.data_->pending)
    return caors::unexpected{material_issue::not_ready};
  if (state.data_ && state.data_->owner != data_)
    return caors::unexpected{material_issue::incompatible};
  if (input.window && !input.window->window_for(d))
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
  caors::vector<draw_batch> batches;
  if (state.data_)
    batches.swap(state.data_->batches);
  auto list = detail::draw_list_access::collect(d, visible, &batches);
  if (list.failed())
    return caors::unexpected{material_issue::incompatible};
  std::unique_ptr<forward_view_state::state> fresh;
  if (!state.data_)
    fresh = std::make_unique<forward_view_state::state>();
  auto& s = fresh ? *fresh : *state.data_;
  const auto size = plan.value().resolution();
  // 同一协调器绑定同一设备和归档，只有尺寸改变时才重新查询驱动。
  if (s.checked_resolution != size && data_->depth_shadows) {
    auto supported =
        d.check_texture({size, size, 1, 1, gpu::texture_format::depth32_float,
                         gpu::texture_usage::render_attachment | gpu::texture_usage::sampled});
    if (supported.failed() && supported.error() != caors::errc::unsupported)
      return caors::unexpected{material_issue::invalid_resource};
    s.checked_resolution = size;
    if (s.depth_only != supported.ok()) {
      // 格式切换同时改变场景的纹理与采样器布局。旧配方独立保活旧槽。
      s.scene_pool = {};
      s.depth_only = supported.ok();
    }
  }
  const auto budget = input.uploads == gpu::upload_policy::queued ? input.extra_cache_bytes : 0;
  const auto history = detail::shadow_history_bytes(plan.value(), budget);
  const auto share = (budget - history) / (2 + plan.value().layers().size());
  s.sky_pool.set_budget(share);
  s.scene_pool.set_budget(share);
  for (auto& pool : s.shadow_pools)
    pool.set_budget(share);
  auto target = gpu::texture_format::rgba16_float;
  auto surface = [&] {
    if (!input.window)
      return forward_path::disabled;
    auto packets = list.value().packets();
    if (packets.empty())
      return forward_path::empty_scene;
    if (!s.depth_only)
      return forward_path::depth_shadows_unavailable;
    if (data_->environment.sampling != environment_sampling::prefiltered)
      return forward_path::ambient_cube;
    if (!data_->direct)
      return forward_path::missing_program;
    if (std::ranges::any_of(packets,
                            [](const auto& p) { return p.binding.alpha() != alpha_mode::opaque; }))
      return forward_path::non_opaque;
    auto format = data_->tone.direct_format(*input.window);
    if (format == gpu::texture_format::none)
      return forward_path::unsupported_output;
    target = format;
    return forward_path::enabled;
  }();
  auto sky = opaque_request::sky_impl(d, target, scene.inverse_view_projection(), data_->library,
                                      data_->environment, {.uploads = input.uploads}, &s.sky_pool);
  if (sky.failed())
    return caors::unexpected{sky.error()};
  if (target != gpu::texture_format::rgba16_float)
    sky.value().set_surface_exposure(input.exposure.linear_scale().value());
  if (fresh)
    state.data_ = std::move(fresh);
  for (auto i = plan.value().layers().size(); i < s.shadow_pools.size(); ++i)
    s.shadow_pools[i] = {};
  detail::shadow_draw_source source{visible,
                                    std::make_shared<const draw_list>(std::move(list).value()),
                                    batches, s.shadow_pools, s.depth_only};
  auto shadow =
      s.cache.begin_impl(d, plan.value(), data_->library,
                         {.uploads = input.uploads, .extra_cache_bytes = history}, &source);
  if (shadow.failed()) {
    state.invalidate();
    return caors::unexpected{shadow.error()};
  }
  // 原批次还供下一帧验证边界。仅在主视图需要重排时复制索引，保留实例布局。
  s.ordered.clear();
  if (data_->options.opaque_depth_step > 0 && batches.size() > 1) {
    const auto packets = source.draws->packets();
    auto depth = [&](draw_batch batch) {
      const auto delta = packets[batch.first].center - c.eye;
      const auto z = delta.x * c.forward.x + delta.y * c.forward.y + delta.z * c.forward.z;
      return std::isfinite(z) ? std::floor(double(z) / data_->options.opaque_depth_step) : 0.0;
    };
    auto nearer = [&](draw_batch a, draw_batch b) { return depth(a) < depth(b); };
    if (!std::is_sorted(batches.begin(), batches.end(), nearer)) {
      s.ordered = batches;
      std::stable_sort(s.ordered.begin(), s.ordered.end(), nearer);
    }
  }
  s.owner = data_;
  s.batches.swap(batches);
  s.pending.emplace(forward_view_state::state::work{std::move(source.draws),
                                                    lighting.value(),
                                                    scene.view_projection(),
                                                    input.exposure,
                                                    std::move(sky).value(),
                                                    {},
                                                    {},
                                                    {}});
  s.pending->surface = surface;
  s.pending->window = input.window;
  s.pending->target = target;
  return {};
}

std::optional<material_result<forward_recipe>> forward_view_state::try_take(const gpu::device& d) {
  GRANIT_PROFILE_DETAIL("forward.try_take");
  if (!data_ || !data_->pending)
    return material_result<forward_recipe>{caors::unexpected{material_issue::stale}};
  if (data_->waiter)
    return material_result<forward_recipe>{caors::unexpected{material_issue::not_ready}};
  return advance(*data_, d);
}
std::optional<material_result<forward_recipe>> forward_view_state::advance(state& s,
                                                                           const gpu::device& d) {
  auto& c = *s.owner;
  if (c.queue.check(d, gpu::queue_operation::graphics).failed())
    return material_result<forward_recipe>{caors::unexpected{material_issue::device_mismatch}};
  auto& w = *s.pending;
  auto fail = [&](material_issue issue) -> material_result<forward_recipe> {
    s.pending.reset();
    return caors::unexpected{issue};
  };
  if (!w.scene) {
    GRANIT_PROFILE_DETAIL("forward.scene");
    // 常量只依赖投影计划。首次构造场景绑定时仍须等全部阴影视图就绪。
    auto maps = s.cache.pending_maps();
    auto scene = opaque_request::scene_impl(
        d, *w.draws, w.target, &w.lighting, w.vp, c.library, "mesh", "shadow_ibl", SIZE_MAX, &maps,
        0, &c.environment, w.sky.uploads_, s.ordered.empty() ? s.batches : s.ordered, &s.scene_pool,
        c.options.depth_prepass);
    if (scene.failed())
      return fail(scene.error());
    if (w.target != gpu::texture_format::rgba16_float)
      scene.value().set_surface_exposure(w.exposure.linear_scale().value());
    w.scene.emplace(std::move(scene).value());
  }
  // 先提交场景常量与已就绪的投影实例流，再推进阴影绘制，避免提前单独上传。
  if (!w.uploaded) {
    auto sent = w.scene->prepare_upload(d, &w.sky, s.cache.pending_draw());
    if (sent.failed())
      return fail(sent.error());
    if (!sent.value())
      return {};
    w.uploaded = true;
  }
  if (!w.shadows_ready) {
    GRANIT_PROFILE_DETAIL("forward.shadow");
    if (auto ready = s.cache.poll(d)) {
      if (ready->failed())
        return fail(ready->error());
      w.shadows_ready = true;
    }
  }
  if (!w.background) {
    GRANIT_PROFILE_DETAIL("forward.sky");
    if (auto sky = w.sky.try_take(d)) {
      if (sky->failed())
        return fail(sky->error());
      w.background.emplace(std::move(*sky).value());
    }
  }
  if (!w.foreground && s.cache.views_ready()) {
    GRANIT_PROFILE_DETAIL("forward.opaque");
    if (auto scene = w.scene->try_take(d)) {
      if (scene->failed())
        return fail(scene->error());
      w.foreground.emplace(std::move(*scene).value());
    }
  }
  if (!w.shadows_ready || !w.background || !w.foreground)
    return {};
  auto combined = w.foreground->with_sky(d, *w.background);
  if (combined.failed())
    return fail(combined.error());
  material_result<forward_recipe> recipe =
      w.surface == forward_path::enabled
          ? material_result<forward_recipe>{forward_recipe::present(combined.value())}
          : forward_recipe::compose(combined.value(), c.tone, w.exposure);
  if (recipe.failed())
    return fail(recipe.error());
  auto& paths = recipe->paths_;
  paths.direct_surface = w.surface;
  if (c.options.opaque_depth_step > 0) {
    if (w.draws->packets().empty())
      paths.depth_sort = forward_path::empty_scene;
    else if (s.batches.empty())
      paths.depth_sort = forward_path::blended;
    else if (s.batches.size() == 1)
      paths.depth_sort = forward_path::single_batch;
    else
      paths.depth_sort = s.ordered.empty() ? forward_path::already_ordered : forward_path::enabled;
  }
  if (w.window && !recipe->direct_surface()) {
    auto output = recipe->to_surface(*w.window);
    if (output.failed())
      return fail(output.error());
    recipe->definition.add(requirement::required,
                           [surface = output.value()](const gpu::device&) { return surface; });
  }
  s.pending.reset();
  return recipe;
}
} // namespace granit::rendering
