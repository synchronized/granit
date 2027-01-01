// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../gpu/device_borrow.h"
#include "../mask.h"
#include "caster_list.h"
#include <algorithm>
#include <caors/containers/vector.h>
#include <granit/standard/forward/opaque.h>
#include <string>

namespace granit::rendering {
namespace rg = render_graph;
namespace {
constexpr auto format = gpu::texture_format::rgba8_unorm;
constexpr auto failed = caors::unexpected{material_issue::invalid_resource};
bool same(const draw_list& a, const draw_list& b) {
  return std::ranges::equal(
      a.packets(), b.packets(), [](const draw_packet& x, const draw_packet& y) {
        return x.id == y.id && x.pose == y.pose && x.animation == y.animation &&
               x.world == y.world && x.part.source == y.part.source &&
               x.part.first == y.part.first && x.part.count == y.part.count &&
               x.binding.sidedness() == y.binding.sidedness() &&
               x.binding.alpha() == y.binding.alpha() && x.binding.group() == y.binding.group();
      });
}
struct shadow_target {
  std::shared_ptr<gpu::texture> texture;
  rg::pass_observer observer;
  bool complete(const gpu::queue& queue) const {
    auto last = observer.latest();
    if (!last)
      return false;
    auto done = queue.reached(last->point());
    return done && *done;
  }
};
}
struct shadow_maps::prepared {
  gpu::texture_desc desc;
  struct layer {
    shadow_target target;
    forward_opaque draw;
  };
  caors::vector<layer> layers;
};
std::optional<shadow_sample> shadow_maps::sample(std::size_t index) const noexcept {
  if (!data_ || data_->comparison || index >= data_->views.size())
    return {};
  const auto& rows = data_->rows;
  const auto i = static_cast<int>(index);
  caors::mat4 matrix{};
  for (int column = 0; column < 4; ++column)
    matrix[column] = rows[4 * index + static_cast<std::size_t>(column)];
  return shadow_sample{data_->views[index].ref(),        matrix,      rows[16],
                       i ? rows[17][i - 1] : rows[19].z, rows[17][i], rows[18][i],
                       data_->passes->desc.width};
}
std::span<const rg::version> shadow_maps::outputs(const blackboard& board) const noexcept {
  if (data_)
    if (auto* versions = board.get(data_->output))
      return *versions;
  return {};
}
readiness shadow_maps::prepare(const feature_input& ctx) const noexcept {
  if (!data_)
    return readiness::unavailable;
  for (auto& v : data_->views)
    if (!ctx.device.contains(v.ref()))
      return readiness::unavailable;
  return readiness::ready;
}
bool shadow_maps::build(const feature_input& ctx, blackboard& board, rg::builder& graph) const {
  if (!data_)
    return false;
  auto& passes = *data_->passes;
  caors::vector<rg::version> outputs;
  for (auto& layer : passes.layers) {
    auto suffix = std::to_string(outputs.size());
    auto slot = graph.import_texture(
        "shadow.map." + suffix, passes.desc,
        std::shared_ptr<const gpu::texture>(data_->passes, layer.target.texture.get()));
    if (slot.failed())
      return false;
    auto initial = slot.value().initial();
    if (layer.target.complete(ctx.device.default_queue())) {
      outputs.push_back(initial);
      continue;
    }
    auto pass = graph.add_pass("shadow." + suffix);
    if (pass.failed())
      return false;
    auto write = [&](rg::version input) {
      return graph.write(pass.value(), input, rg::write_mode::discard, {}, rg::coverage::full);
    };
    auto output = write(initial);
    if (output.failed())
      return false;
    auto depth = output.value();
    std::optional<rg::version> color;
    if (!data_->comparison) {
      auto attachment =
          graph.create_texture("shadow.depth." + suffix, {passes.desc.width, passes.desc.height, 1,
                                                          1, gpu::texture_format::depth32_float,
                                                          gpu::texture_usage::render_attachment});
      if (attachment.failed())
        return false;
      auto z = write(attachment.value());
      if (z.failed())
        return false;
      depth = z.value();
      color = output.value();
    }
    if (!layer.draw.record(graph, pass.value(), color, depth) ||
        graph.observe(pass.value(), layer.target.observer).failed())
      return false;
    outputs.push_back(output.value());
  }
  return board.put(data_->output, std::move(outputs));
}
struct shadow_cache::state {
  gpu::queue queue;
  gpu::sampler_request sampler;
  gpu::upload_policy uploads{};
  gpu::shader_library library;
  gpu::texture_desc desc;
  std::shared_ptr<shadow_maps::data> images = std::make_shared<shadow_maps::data>();
  caors::vector<std::shared_ptr<const draw_list>> lists;
  struct history {
    shadow_target previous, older;
  };
  caors::vector<history> retired;
  struct job {
    opaque_request request;
    gpu::texture_request texture;
    std::shared_ptr<gpu::texture> target;
    gpu::texture_view_request view;
    std::optional<forward_opaque> draw;
  };
  caors::vector<job> jobs;
  std::size_t current{};
};
shadow_cache::shadow_cache() = default;
shadow_cache::~shadow_cache() = default;
shadow_cache::shadow_cache(shadow_cache&&) noexcept = default;
shadow_cache& shadow_cache::operator=(shadow_cache&&) noexcept = default;
void shadow_cache::invalidate() noexcept { state_.reset(); }
material_result<bool> shadow_cache::begin(const gpu::device& d, const shadow_plan& plan,
                                          gpu::shader_library library,
                                          shadow_cache_options options) {
  return begin_impl(d, plan, std::move(library), options, nullptr);
}
material_result<bool> shadow_cache::begin_impl(const gpu::device& d, const shadow_plan& plan,
                                               gpu::shader_library library,
                                               shadow_cache_options options,
                                               detail::shadow_draw_source* source) {
  auto next = std::make_unique<state>();
  next->queue = d.default_queue();
  next->uploads = options.uploads;
  if (next->queue.check(d, gpu::queue_operation::graphics).failed() || plan.layers().empty())
    return caors::unexpected{material_issue::incompatible};
  next->library = std::move(library);
  auto size = plan.resolution();
  const bool native = source && source->depth_only;
  const auto cast = native ? "depth_cast" : "cast";
  const auto masked = native ? "masked_depth_cast" : "masked_cast";
  next->desc = {size,
                size,
                1,
                1,
                native ? gpu::texture_format::depth32_float : format,
                gpu::texture_usage::render_attachment | gpu::texture_usage::sampled};
  auto& image = *next->images;
  image.source = plan.source_;
  image.direction = plan.direction_;
  image.cone = plan.cone_;
  image.rows[16] = plan.axis_;
  image.rows[19] = {0, float(plan.layers().size()), plan.layers()[0].near_distance, float(size)};
  for (auto& layer : plan.layers()) {
    auto i = next->lists.size();
    // 独立裁剪后才能复用主视图。混合透明包只从阴影副本中移除。
    if (source && source->reusable(layer.casters)) {
      next->lists.push_back(source->draws);
    } else {
      auto list = draw_list::collect(d, layer.casters);
      if (list.failed())
        return caors::unexpected{material_issue::device_mismatch};
      std::erase_if(detail::draw_list_access::packets(list.value()), detail::blended);
      next->lists.push_back(std::make_shared<const draw_list>(std::move(list).value()));
    }
    // 阴影计划最多包含四层，每层对应一个向量分量。
    const auto component = static_cast<int>(i);
    image.rows[17][component] = layer.far_distance;
    image.rows[18][component] = plan.depth_bias_;
    for (int c = 0; c < 4; ++c) {
      auto v = layer.view_projection[c];
      image.rows[4 * i + std::size_t(c)] = {v.x, v.y, v.z, v.w};
    }
  }
  // 比较完整绘制条件和不可变制品身份，不以场景局部序号或哈希判等。
  auto matches = [&] {
    for (auto name : {"skin_cast", "skin_masked_cast", "vat_cast", "vat_masked_cast"}) {
      auto fragment = std::string_view{name}.ends_with("masked_cast") ? masked : cast;
      auto old_skin = detail::standard_stages(state_->library, name, fragment);
      auto new_skin = detail::standard_stages(next->library, name, fragment);
      if (old_skin.vertex != new_skin.vertex || old_skin.fragment != new_skin.fragment)
        return false;
    }
    auto previous = detail::standard_stages(state_->library, "textured_mesh", masked);
    auto current = detail::standard_stages(next->library, "textured_mesh", masked);
    if (previous.vertex != current.vertex || previous.fragment != current.fragment)
      return false;
    auto before = detail::standard_stages(state_->library, "mesh", cast);
    auto after = detail::standard_stages(next->library, "mesh", cast);
    return before.vertex && before.fragment && before.vertex == after.vertex &&
           before.fragment == after.fragment;
  };
  const bool keep_extra = options.uploads == gpu::upload_policy::queued &&
                          detail::shadow_history_bytes(plan, options.extra_cache_bytes) != 0;
  if (state_ && !keep_extra)
    for (auto& old : state_->retired)
      old.older.texture.reset();
  if (state_ && state_->desc.format == next->desc.format && state_->uploads == options.uploads &&
      state_->queue.check(d, gpu::queue_operation::graphics).ok() &&
      state_->images->rows == image.rows && state_->images->direction == image.direction &&
      state_->images->source == image.source && state_->images->cone == image.cone && matches() &&
      std::ranges::equal(state_->lists, next->lists, [](auto& a, auto& b) { return same(*a, *b); }))
    return state_->jobs.empty() &&
           std::ranges::all_of(state_->images->passes->layers,
                               [&](auto& layer) { return layer.target.complete(state_->queue); });
  image.passes = std::make_shared<shadow_maps::prepared>();
  image.passes->desc = next->desc;
  // 采样器只依赖设备。旧快照与在途命令继续持有自己的引用。
  if (native) {
    if (state_ && state_->images->comparison && d.contains(state_->images->comparison->ref()))
      image.comparison = state_->images->comparison;
    else {
      image.comparison = std::make_shared<gpu::sampler>();
      next->sampler = d.request_sampler({.min_filter = gpu::filter_mode::linear,
                                         .mag_filter = gpu::filter_mode::linear,
                                         .compare = gpu::compare_mode::less_equal});
    }
  }
  const bool compatible = state_ && state_->desc.format == next->desc.format &&
                          state_->jobs.empty() && state_->desc.width == size &&
                          state_->lists.size() == plan.layers().size() &&
                          state_->queue.check(d, gpu::queue_operation::graphics).ok();
  if (compatible)
    next->retired.reserve(plan.layers().size());
  for (auto& layer : plan.layers()) {
    auto& list = next->lists[next->jobs.size()];
    auto batches =
        source && source->draws == list ? source->batches : std::span<const draw_batch>{};
    auto* pool = source && next->jobs.size() < source->storage.size()
                     ? &source->storage[next->jobs.size()]
                     : nullptr;
    auto pass = opaque_request::scene_impl(
        d, *list, native ? gpu::texture_format::none : format, nullptr, layer.view_projection,
        next->library, "mesh", cast, SIZE_MAX, nullptr, 0, nullptr, options.uploads, batches, pool);
    if (pass.failed())
      return caors::unexpected{pass.error()};
    state::job job{std::move(pass).value(), {}, {}, {}, {}};
    if (compatible) {
      // 只保留纹理与提交观察者。旧快照、独立视图或在途命令仍持有时禁止覆盖。
      auto index = next->jobs.size();
      auto& history = next->retired.emplace_back();
      history.previous = state_->images->passes->layers[index].target;
      if (!state_->retired.empty()) {
        const auto& old = state_->retired[index];
        auto available = [&](const shadow_target& spare) {
          return spare.texture && spare.texture.use_count() == 1 && spare.complete(next->queue) &&
                 gpu::detail::device_borrow::texture_idle(d, spare.texture->ref());
        };
        if (available(old.previous)) {
          job.target = old.previous.texture;
        } else if (keep_extra) {
          // 双帧交替时上一代可能仍被引用。仅在预算内多留一代。
          history.older = old.previous;
          if (available(old.older))
            job.target = old.older.texture;
        }
        if (job.target)
          job.view = d.request_texture_view(job.target->ref(), {0, 1, 0, 1});
      }
    }
    if (!job.target)
      job.texture = d.request_texture(next->desc);
    next->jobs.push_back(std::move(job));
  }
  state_ = std::move(next);
  return false;
}
shadow_maps shadow_cache::pending_maps() const { return shadow_maps(state_->images); }
opaque_request* shadow_cache::pending_draw() noexcept {
  if (state_->jobs.empty())
    return nullptr;
  auto& job = state_->jobs[state_->current];
  return job.draw ? nullptr : &job.request;
}
bool shadow_cache::views_ready() const noexcept {
  return state_->images->views.size() == state_->lists.size();
}

void shadow_cache::watch(gpu::detail::notification& node, bool attach) noexcept {
  auto& j = state_->jobs[state_->current];
  auto* waiter = attach ? &node : nullptr;
  if (state_->images->comparison && state_->images->comparison->empty())
    gpu::detail::async_access::attach(state_->sampler, waiter);
  else if (!j.target)
    gpu::detail::async_access::attach(j.texture, waiter);
  else if (state_->images->views.size() == state_->current)
    gpu::detail::async_access::attach(j.view, waiter);
  else
    j.request.watch(node, attach);
}

material_result<bool> shadow_cache::advance(const gpu::device& d) {
  auto& s = *state_;
  if (s.queue.check(d, gpu::queue_operation::graphics).failed())
    return caors::unexpected{material_issue::device_mismatch};
  if (s.images->comparison && s.images->comparison->empty()) {
    auto ready = s.sampler.try_take();
    if (!ready)
      return false;
    if (ready->failed())
      return failed;
    *s.images->comparison = std::move(*ready).value();
  }
  if (s.jobs.empty())
    return true;
  while (s.current < s.jobs.size()) {
    auto& j = s.jobs[s.current];
    if (!j.target) {
      auto target = j.texture.try_take();
      if (!target)
        return false;
      if (target->failed())
        return failed;
      j.target = std::make_shared<gpu::texture>(std::move(*target).value());
      j.view = d.request_texture_view(j.target->ref(), {0, 1, 0, 1});
    }
    if (!j.draw) {
      auto ready = j.request.try_take(d);
      if (ready) {
        if (ready->failed())
          return caors::unexpected{ready->error()};
        j.draw = std::move(*ready).value();
      }
    }
    if (s.images->views.size() == s.current) {
      auto view = j.view.try_take();
      if (!view)
        return false;
      if (view->failed())
        return failed;
      s.images->views.push_back(std::move(*view).value());
    }
    if (!j.draw)
      return false;
    s.images->passes->layers.push_back({{std::move(j.target), {}}, std::move(*j.draw)});
    ++s.current;
  }
  s.jobs.clear();
  return true;
}
std::optional<material_result<shadow_maps>> shadow_cache::poll(const gpu::device& d) {
  if (!state_)
    return caors::unexpected{material_issue::stale};
  auto status = advance(d);
  if (status.failed()) {
    invalidate();
    return caors::unexpected{status.error()};
  }
  if (!status.value())
    return {};
  return shadow_maps(state_->images);
}
} // namespace granit::rendering
