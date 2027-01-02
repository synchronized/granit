// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <caors/containers/vector.h>
#ifdef CAORS_PROFILE_TRACY
#include <caors/profiling/profiling.h>
#endif
#include "../shared/resource_shape.h"
#include "definition.h"

namespace granit::render_graph {
namespace {
struct allocation {
  gpu::buffer buffer;
  gpu::texture texture;
  gpu::buffer_ref bytes;
  gpu::texture_ref image;
  std::optional<gpu::buffer_request> buffer_request;
  std::optional<gpu::texture_request> image_request;
};
// 仅为图内临时纹理保存附件。键不借用旧计划，也不包含逐帧重写的常量值。
struct attachment_key {
  detail::action action;
  gpu::texture_ref image, source;
  gpu::texture_view_desc view;
  gpu::bind_group_layout_ref layout;
  bool operator==(const attachment_key&) const = default;
};
struct attachment {
  std::optional<attachment_key> key;
  gpu::texture_view view, depth, source;
  gpu::buffer constants;
  gpu::bind_group group;
  std::optional<gpu::texture_view_request> source_request;
  std::optional<gpu::buffer_request> constant_request;
  std::optional<gpu::bind_group_request> group_request;
  std::optional<gpu::texture_view_request> request, depth_request;
};
template <class T>
caors::result<bool, issue> collect(std::optional<gpu::request<T>>& pending, T& owner,
                                   allocation_decision* decision = nullptr) {
  if (!pending)
    return true;
  auto ready = pending->try_take();
  if (!ready)
    return false;
  if (ready->failed()) {
    if (decision) {
      decision->status = allocation_status::failed;
      decision->failure = ready->error().issue;
      decision->required = ready->error().required;
      decision->available = ready->error().available;
    }
    return caors::unexpected{issue::allocation_failed};
  }
  if (decision)
    decision->status = allocation_status::allocated;
  owner = std::move(*ready).value();
  pending.reset();
  return true;
}
bool encode(gpu::command_encoder& encoder, const detail::command& c,
            const caors::vector<allocation>& objects, const attachment& view,
            gpu::texture_view_ref surface) {
  auto src = objects[c.resource].bytes;
  switch (c.op) {
  case detail::action::clear:
    return encoder.clear_buffer(src, c.bytes.offset, c.bytes.size).ok();
  case detail::action::copy:
    return encoder.copy_buffer(src, c.bytes.offset, objects[c.target].bytes, c.offset, c.bytes.size)
        .ok();
  case detail::action::read:
    return encoder.read_buffer(src, c.bytes.offset, c.bytes.size).ok();
  case detail::action::clear_texture:
    return encoder.begin_render_pass(view.view.ref(), gpu::attachment_load::clear, {}, {}, c.label)
               .ok() &&
           encoder.end_pass().ok();
  case detail::action::fullscreen:
    return encoder.upload_buffer(view.constants.ref(), 0, std::as_bytes(std::span(c.constants)))
               .ok() &&
           encoder
               .begin_render_pass(c.surface ? surface : view.view.ref(),
                                  gpu::attachment_load::clear, view.group.ref(), {}, c.label)
               .ok() &&
           encoder.draw(c.pipeline, 3).ok() && encoder.end_pass().ok();
  case detail::action::draw_color:
    return encoder
               .begin_render_pass(view.view.ref(), gpu::attachment_load::clear, c.inputs.groups(),
                                  {}, c.label)
               .ok() &&
           encoder.draw(c.pipeline, c.vertices).ok() && encoder.end_pass().ok();
  case detail::action::draw_depth:
  case detail::action::layer:
  case detail::action::draw_opaque: {
    auto load = c.load;
    auto begin = [&](gpu::render_bindings groups) {
      if (c.op == detail::action::draw_depth)
        return encoder.begin_depth_pass({view.view.ref(), load}, groups, c.label);
      gpu::depth_attachment depth{};
      if (c.op == detail::action::draw_opaque)
        depth = {view.depth.ref(), c.preserve_depth ? gpu::attachment_load::load : load};
      return encoder.begin_render_pass(c.surface ? surface : view.view.ref(), load, groups, depth,
                                       c.label);
    };
    if (c.draws.empty())
      return begin({}).ok() && encoder.end_pass().ok();
    // 同一命令内附件和标签固定。只合并绑定组逐槽相同的连续绘制，保持原顺序。
    for (std::size_t i = 0; i < c.draws.size();) {
      const auto groups = c.draws[i].inputs.groups();
      if (begin(groups).failed())
        return false;
      do {
        const auto& draw = c.draws[i++];
        auto result = draw.streams.empty()
                          ? encoder.draw(draw.pipeline, draw.vertices)
                          : encoder.draw_geometry(
                                draw.pipeline, {draw.streams, draw.indices, draw.vertices,
                                                draw.first, draw.count, draw.instances, draw.clip});
        if (result.failed())
          return false;
      } while (i < c.draws.size() && std::ranges::equal(groups, c.draws[i].inputs.groups()));
      if (encoder.end_pass().failed())
        return false;
      load = gpu::attachment_load::load;
    }
    return true;
  }
  case detail::action::read_texture:
    return encoder.read_texture(view.view.ref()).ok();
  }
  return false;
}
}
struct execution::state {
  gpu::queue queue;
  caors::vector<binding> inputs;
  caors::vector<allocation> objects;
  caors::vector<detail::command> operations;
  caors::vector<attachment> views;
  std::optional<gpu::command_buffer> commands;
  std::optional<gpu::submission> submitted;
  std::size_t reused{};
  std::optional<gpu::pixel_extent> extent;
  gpu::texture_view_ref bound;
  bool prepared{}, requested{};

  caors::result<bool, issue> prepare(const gpu::device& device,
                                     std::span<allocation_decision> decisions) {
    if (prepared)
      return true;
    for (std::size_t i = 0; i < objects.size(); ++i) {
      auto& o = objects[i];
      auto* decision = decisions.empty() ? nullptr : &decisions[i];
      if (o.buffer_request) {
        auto done = collect(o.buffer_request, o.buffer, decision);
        if (done.failed() || !done.value())
          return done;
        o.bytes = o.buffer.ref();
      }
      if (o.image_request) {
        auto done = collect(o.image_request, o.texture, decision);
        if (done.failed() || !done.value())
          return done;
        o.image = o.texture.ref();
      }
    }
    if (!requested) {
      views.resize(operations.size());
      for (std::size_t i = 0; i < operations.size(); ++i) {
        auto& op = operations[i];
        auto& slot = views[i];
        auto image = op.surface ? gpu::texture_ref{} : objects[op.resource].texture.ref();
        auto source = (op.op == detail::action::fullscreen || op.op == detail::action::draw_opaque)
                          ? objects[op.target].texture.ref()
                          : gpu::texture_ref{};
        const bool reusable =
            (op.surface || image != gpu::texture_ref{}) &&
            ((op.op != detail::action::fullscreen && op.op != detail::action::draw_opaque) ||
             source != gpu::texture_ref{});
        const attachment_key key{op.op, image, source, op.view, op.layout};
        if (reusable && slot.key == key &&
            (op.op != detail::action::fullscreen || device.contains(op.layout)))
          continue;
        slot = {};
        if (reusable)
          slot.key = key;
        if (op.op == detail::action::fullscreen) {
          if (!op.surface)
            views[i].request = device.request_texture_view(objects[op.resource].image, op.view);
          views[i].source_request = device.request_texture_view(objects[op.target].image, op.view);
          views[i].constant_request = device.request_buffer(
              {sizeof(op.constants), gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
        }
        if (op.op == detail::action::draw_opaque)
          views[i].depth_request = device.request_texture_view(objects[op.target].image, op.view);
        if (op.op == detail::action::draw_depth || op.op == detail::action::layer ||
            (op.op == detail::action::draw_opaque && !op.surface) ||
            op.op == detail::action::draw_color || op.op == detail::action::clear_texture ||
            op.op == detail::action::read_texture)
          views[i].request = device.request_texture_view(objects[op.resource].image, op.view);
      }
      requested = true;
    }
    for (std::size_t i = 0; i < views.size(); ++i) {
      auto& v = views[i];
      auto& op = operations[i];
      if (op.op == detail::action::fullscreen) {
        auto source = collect(v.source_request, v.source);
        if (source.failed() || !source.value())
          return source;
        auto buffer = collect(v.constant_request, v.constants);
        if (buffer.failed() || !buffer.value())
          return buffer;
        // 图内版本只有在本次执行分配后才能绑定。
        if (!v.group_request && v.group.ref() == gpu::bind_group_ref{}) {
          gpu::binding entries[] = {{0, v.source.ref()},
                                    {1, v.constants.ref(), 0, sizeof(op.constants)}};
          v.group_request = device.request_bind_group(op.layout, entries);
        }
        auto group = collect(v.group_request, v.group);
        if (group.failed() || !group.value())
          return group;
      }
      auto depth = collect(v.depth_request, v.depth);
      if (depth.failed() || !depth.value())
        return depth;
      auto done = collect(v.request, v.view);
      if (done.failed() || !done.value())
        return done;
    }
    prepared = true;
    // 待所有异步分配就绪再取得图像，避免浏览器跨事件持有当前纹理。
    if (extent)
      return true;
    return record(device);
  }
  caors::result<bool, issue> record(const gpu::device& device) {
#ifdef CAORS_PROFILE_TRACY
    CAORS_PROFILE_SCOPE("render.graph.record");
#endif
    auto encoder = device.create_command_encoder("Render Graph");
    if (encoder.failed())
      return caors::unexpected{issue::recording_failed};
    {
      auto trace = encoder.value().execution_scope("Render Graph");
      for (std::size_t i = 0; i < operations.size(); ++i)
        if (!encode(encoder.value(), operations[i], objects, views[i], bound))
          return caors::unexpected{issue::recording_failed};
    }
    auto result = std::move(encoder).value().finish("Render Graph");
    if (result.failed())
      return caors::unexpected{issue::recording_failed};
    commands = std::move(result).value();
    return true;
  }
};
execution::execution(compiled_plan plan, allocation_tracking tracking) : plan_(std::move(plan)) {
  if (tracking == allocation_tracking::enabled)
    decisions_.emplace();
}
execution::execution(execution&&) noexcept = default;
execution& execution::operator=(execution&&) noexcept = default;
execution::~execution() = default;
std::span<const allocation_decision> execution::allocations() const noexcept {
  return decisions_ ? std::span<const allocation_decision>(*decisions_)
                    : std::span<const allocation_decision>{};
}
void execution::replace_plan(compiled_plan next) noexcept {
  if (decisions_)
    decisions_->clear();
  if (!state_ || !state_->submitted || !next.data_) {
    state_.reset();
  } else {
    const auto& old = plan_.data_->source->resources;
    const auto& resources = next.data_->source->resources;
    for (std::size_t i = 0; i < state_->objects.size(); ++i) {
      if (i >= resources.size() || !old[i].transient || !resources[i].transient ||
          old[i].name != resources[i].name || old[i].desc != resources[i].desc) {
        if (!state_->objects[i].texture.empty())
          state_->views.clear();
        state_->objects[i] = {};
      }
    }
    if (state_->objects.size() > resources.size())
      state_->objects.resize(resources.size());
    state_->reused = 0;
  }
  plan_ = std::move(next);
}
void execution::reset() noexcept {
  state_.reset();
  if (decisions_)
    decisions_->clear();
}
void execution::abandon() noexcept {
  // 保留已经观察到的结果。未取回的异步请求随批次释放，不能当作分配失败。
  state_.reset();
  if (decisions_)
    for (auto& item : *decisions_)
      if (item.status == allocation_status::pending)
        item.status = allocation_status::abandoned;
}
std::size_t execution::reused() const noexcept { return state_ ? state_->reused : 0; }
caors::result<void, issue> execution::begin(const gpu::device& device,
                                            std::span<const binding> inputs, std::uint64_t budget,
                                            diagnostic* where) {
  if (where)
    *where = {};
  if (!plan_.data_ || (state_ && !state_->submitted))
    return caors::unexpected{issue::invalid_execution};
  auto& plan = *plan_.data_;
  std::string_view failed;
  auto checked = graph(plan.source).check_imports(device, inputs, where ? &failed : nullptr);
  if (checked.failed()) {
    if (where)
      where->resource_name = failed;
    return checked;
  }
  auto batch = std::make_unique<state>();
  batch->queue = device.default_queue();
  if (batch->queue.check(device, gpu::queue_operation::transfer).failed())
    return caors::unexpected{issue::invalid_execution};
  auto& resources = plan.source->resources;
  caors::vector<bool> required(resources.size());
  if (decisions_) {
    decisions_->clear();
    decisions_->reserve(resources.size());
    for (auto& resource : resources)
      decisions_->push_back({resource.name});
  }
  for (auto i : plan.schedule)
    for (auto& a : plan.source->passes[i].accesses) {
      auto index = a.resource_index;
      required[index] = resources[index].transient;
      if (decisions_)
        (*decisions_)[index].status =
            required[index] ? allocation_status::not_requested : allocation_status::imported;
    }
  for (std::size_t i = 0; i < resources.size(); ++i) {
    if (!required[i])
      continue;
    auto& desc = resources[i].desc;
    auto* buffer = std::get_if<gpu::buffer_desc>(&desc);
    auto bytes =
        buffer ? buffer->size : gpu::detail::texture_bytes(std::get<gpu::texture_desc>(desc));
    if (!bytes || bytes > budget) {
      if (where)
        where->resource_name = resources[i].name;
      if (decisions_) {
        auto& item = (*decisions_)[i];
        item.status = allocation_status::budget_exceeded;
        item.required = bytes;
        item.available = budget;
      }
      return caors::unexpected{issue::budget_exceeded};
    }
    budget -= bytes;
  }
  batch->inputs.assign(inputs.begin(), inputs.end());
  auto recorded = plan_.record(batch->operations, where);
  if (recorded.failed())
    return recorded;
  if (batch->operations.empty())
    return caors::unexpected{issue::invalid_execution};
  for (auto& op : batch->operations) {
    if (op.op == detail::action::fullscreen) {
      if (budget < sizeof(op.constants)) {
        if (where)
          where->pass_name = op.label;
        return caors::unexpected{issue::budget_exceeded};
      }
      budget -= sizeof(op.constants);
    }
    if (op.surface) {
      auto& src = std::get<gpu::texture_desc>(resources[op.target].desc);
      batch->extent = op.surface_size.value_or(gpu::pixel_extent{src.width, src.height});
    }
  }
  batch->objects.resize(resources.size());
  auto bind = [&](const binding& b) {
    auto& o = batch->objects[b.input_.index_];
    if (auto* ref = std::get_if<gpu::buffer_ref>(&b.ref_))
      o.bytes = *ref;
    else
      o.image = std::get<gpu::texture_ref>(b.ref_);
  };
  for (auto& b : plan.source->fixed)
    bind(b);
  for (auto& b : batch->inputs)
    bind(b);
  // 计划更新可能改变裁剪结果，逐项检查前批是否真的分配过。
  auto reason = reuse_reason::no_previous;
  if (state_) {
    // 完成失败会关闭旧设备，切换设备重试时仍保留原始失败事实。
    auto status = state_->submitted->status();
    if (status && status->failed())
      reason = reuse_reason::previous_failed;
    else if (state_->queue.check(device, gpu::queue_operation::transfer).failed())
      reason = reuse_reason::incompatible_device;
    else
      reason = status ? reuse_reason::previous_succeeded : reuse_reason::in_flight;
  }
  if (reason != reuse_reason::previous_succeeded)
    state_.reset();
  else {
    // 裁剪变化时先释放不再使用的附件和分配，避免旧批占用新批预算。
    for (std::size_t i = 0; i < state_->objects.size(); ++i)
      if (!required[i]) {
        if (!state_->objects[i].texture.empty())
          state_->views.clear();
        state_->objects[i] = {};
      }
    batch->views = std::move(state_->views);
  }
  for (std::size_t i = 0; i < resources.size(); ++i) {
    if (!required[i])
      continue;
    auto& o = batch->objects[i];
    auto& desc = resources[i].desc;
    const bool reuse = state_ && i < state_->objects.size() &&
                       (!state_->objects[i].texture.empty() || !state_->objects[i].buffer.empty());
    if (decisions_) {
      auto& item = (*decisions_)[i];
      item.reuse = state_ && !reuse ? reuse_reason::no_previous : reason;
      item.status = reuse ? allocation_status::reused : allocation_status::pending;
    }
    if (reuse) {
      o = std::move(state_->objects[i]);
      ++batch->reused;
    } else if (auto* buffer = std::get_if<gpu::buffer_desc>(&desc))
      o.buffer_request = device.request_buffer(*buffer, resources[i].name);
    else
      o.image_request =
          device.request_texture(std::get<gpu::texture_desc>(desc), resources[i].name);
  }
  state_ = std::move(batch);
  return {};
}
caors::result<bool, issue> execution::poll(const gpu::device& device) {
  if (!state_ || state_->submitted)
    return caors::unexpected{issue::invalid_execution};
  if (state_->queue.check(device, gpu::queue_operation::transfer).failed()) {
    abandon();
    return caors::unexpected{issue::invalid_execution};
  }
  auto valid = graph(plan_.data_->source).validate_imports(device, state_->inputs);
  if (valid.failed()) {
    abandon();
    return caors::unexpected{valid.error()};
  }
  auto result = state_->prepare(device, decisions_ ? std::span(*decisions_)
                                                   : std::span<allocation_decision>{});
  if (result.failed())
    abandon();
  return result;
}
caors::result<gpu::submit_receipt, issue> execution::submit(const gpu::device& device) {
  return submit_impl(device, nullptr);
}
caors::result<gpu::submit_receipt, issue> execution::submit(const gpu::device& device,
                                                            const gpu::acquired_image& image) {
  return submit_impl(device, &image);
}
caors::result<gpu::submit_receipt, issue> execution::submit_impl(const gpu::device& device,
                                                                 const gpu::acquired_image* image) {
  if (!state_ || state_->submitted || !state_->prepared ||
      state_->extent.has_value() != (image != nullptr))
    return caors::unexpected{issue::invalid_execution};
  auto ready = poll(device);
  if (ready.failed())
    return caors::unexpected{ready.error()};
  if (image) {
    auto config = image->configuration();
    auto view = image->view();
    if (config.failed() || !device.contains(view))
      return caors::unexpected{issue::expired_resource};
    if (config.value().pixels.width != state_->extent->width ||
        config.value().pixels.height != state_->extent->height ||
        (state_->commands && state_->bound != view))
      return caors::unexpected{issue::incompatible_resource};
    if (!state_->commands) {
      state_->bound = view;
      auto recorded = state_->record(device);
      if (recorded.failed()) {
        abandon();
        return caors::unexpected{recorded.error()};
      }
    }
  }
  auto receipt = state_->queue.submit(*state_->commands);
  if (receipt.accepted()) {
    state_->submitted = receipt.observer;
    // 只有保留在最终调度中的 Pass 才真正写入本批命令。
    for (auto i : plan_.data_->schedule)
      if (auto& tracking = plan_.data_->source->passes[i].observer)
        *tracking->last_ = receipt.observer;
    state_->commands.reset();
    for (auto& view : state_->views)
      if (!view.key)
        view = {};
    state_->inputs.clear();
    state_->operations.clear();
  } else if (receipt.status != gpu::submit_status::rejected_reusable)
    abandon();
  return receipt;
}
} // namespace granit::render_graph
