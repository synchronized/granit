// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/containers/map.h>
#include <caors/containers/vector.h>
#ifdef CAORS_PROFILE_TRACY
#include <caors/profiling/profiling.h>
#endif
#include "command/recording.h"
#include <algorithm>
#include <bit>

namespace granit::gpu::detail {
void abandon(recording* op) noexcept {
  if (op) {
    op->detach();
    op->returned.store(true);
  }
}
caors::errc end_recording(recording* op) noexcept {
  if (!op || op->top || op->commands().active != pass_kind::outside || op->commands().uses.empty())
    return caors::errc::invalid_argument;
  if (op->stopped.load())
    return caors::errc::cancelled;
  auto& work = op->commands();
  work.streaming = std::all_of(work.uses.begin(), work.uses.end(), [](const command_use& use) {
    return use.kind == access_kind::upload || use.kind == access_kind::upload_texture ||
           use.kind == access_kind::read_buffer || use.kind == access_kind::read_texture;
  });
  return work.finish() ? caors::errc::success : caors::errc::backend_failure;
}
namespace {
caors::errc stage(recording* op, resource_id id, std::uint64_t offset, std::uint64_t size,
                  const std::byte* input, bool image, const texture_region* region = nullptr,
                  std::size_t stride = 0, std::size_t pitch = 0) noexcept {
  using caors::errc;
  if (!op || op->commands().active != pass_kind::outside || (!input && op->commands().output) ||
      (!image && (!size || ((offset | size) & 3u) || size > SIZE_MAX)))
    return errc::invalid_argument;
  if (op->stopped.load())
    return errc::cancelled;
  auto& work = op->commands();
  work.rejection = transfer_issue::failed;
  std::shared_ptr<download_state> output;
#if defined(__cpp_exceptions)
  try {
#endif
    if (!input)
      output = std::make_shared<download_state>();
    work.uses.emplace_back();
#if defined(__cpp_exceptions)
  } catch (...) {
    return errc::out_of_memory;
  }
#endif
  auto& use = work.uses.back();
  auto ref = std::bit_cast<resources::ref>(id);
  bool ok = op->table->retain_pair(ref, ref, [&](const retained& obj, const retained&) {
    if (op->stopped.load())
      return false;
    if (region) {
      auto d = obj->image;
      auto rect = *region;
      if (obj->kind != request_stage::texture || rect.mip >= d.mip_levels ||
          rect.layer >= d.layers || (d.usage | texture_usage::copy_dst) != d.usage)
        return false;
      auto width = std::max(1u, d.width >> rect.mip);
      auto height = std::max(1u, d.height >> rect.mip);
      if (rect.x >= width || rect.y >= height || rect.width > width - rect.x ||
          rect.height > height - rect.y)
        return false;
      use.kind = access_kind::upload_texture;
      use.region = rect;
      use.initializing = op->initializing_texture;
      use.stride = stride;
      use.pitch = pitch;
      use.complete = rect.width == width && rect.height == height;
    } else if (image) {
      if (input || obj->kind != request_stage::texture_view || obj->view.mip_count != 1 ||
          obj->view.layer_count != 1 ||
          (obj->image.usage | texture_usage::copy_src) != obj->image.usage)
        return false;
      output->data.width = std::max(1u, obj->image.width >> obj->view.base_mip);
      output->data.height = std::max(1u, obj->image.height >> obj->view.base_mip);
      auto layout =
          compute_texture_layout(obj->image, {obj->view.base_mip, obj->view.base_layer, 0, 0,
                                              output->data.width, output->data.height});
      if (!layout)
        return false;
      auto row = layout->row_bytes;
      output->block_rows = static_cast<std::size_t>(layout->rows);
      const auto read_pitch = (row + 255) & ~std::uint64_t(255);
      if (read_pitch > UINT32_MAX || read_pitch > SIZE_MAX / output->block_rows)
        return false;
      output->pitch = static_cast<std::size_t>(read_pitch);
      output->row_bytes = static_cast<std::size_t>(row);
      size = read_pitch * output->block_rows;
      use.kind = access_kind::read_texture;
    } else {
      auto usage = input ? buffer_usage::copy_dst : buffer_usage::copy_src;
      if (obj->mapping || obj->kind != request_stage::buffer ||
          (obj->desc.usage | usage) != obj->desc.usage || offset > obj->desc.size ||
          size > obj->desc.size - offset)
        return false;
      use.kind = input ? access_kind::upload : access_kind::read_buffer;
    }
    use.target = obj;
    return true;
  });
  if (!ok) {
    work.uses.pop_back();
    return errc::invalid_argument;
  }
  if (output) {
    output->size = static_cast<std::size_t>(size);
    work.output = std::move(output);
  }
  use.offset = offset;
  use.size = size;
  work.stage_error = errc::success;
  if (!work.stage(use, input)) {
    if (work.stage_error == errc::out_of_memory) {
      work.uses.pop_back();
      if (!input)
        work.output.reset();
      return work.stage_error;
    }
    work.active = pass_kind::failed;
    return errc::backend_failure;
  }
  return errc::success;
}
}
caors::errc stage_bytes(recording* op, resource_id id, std::uint64_t offset, std::uint64_t size,
                        const std::byte* input, bool image) noexcept {
  return stage(op, id, offset, size, input, image);
}
transfer_error append_upload(recording* op, resource_id id, std::uint64_t offset,
                             const texture_region* region, data_layout layout,
                             std::span<const std::byte> data, upload_limits& left) noexcept {
  using caors::errc;
  constexpr auto invalid = transfer_issue::invalid;
  if (!op || data.empty())
    return {invalid, errc::invalid_argument};
  if (op->stopped.load())
    return {transfer_issue::closed, errc::cancelled};
  auto* input = data.data();
  std::uint64_t logical = data.size(), size = logical, stride{}, pitch{};
  if (region) {
    auto ref = std::bit_cast<resources::ref>(id);
    texture_desc image{};
    if (!op->table->retain_pair(ref, ref, [&](const retained& obj, const retained&) {
          if (obj->kind != request_stage::texture)
            return false;
          image = obj->image;
          return true;
        }))
      return {invalid, errc::invalid_argument};
    auto copy = compute_texture_layout(image, *region, layout);
    if (!copy || copy->required_bytes > data.size())
      return {invalid, errc::invalid_argument};
    auto row = copy->row_bytes;
    auto height = copy->rows;
    stride = copy->row_pitch;
    input += layout.offset;
    logical = row * height;
    pitch = (row + 255) & ~std::uint64_t(255);
    if (pitch > UINT32_MAX || pitch > SIZE_MAX / height || stride > SIZE_MAX)
      return {invalid, errc::invalid_argument};
    size = pitch * height;
  }
  if (!left.operations || logical > left.bytes)
    return {transfer_issue::batch_limit, errc::invalid_argument};
  auto code = stage(op, id, offset, size, input, false, region, static_cast<std::size_t>(stride),
                    static_cast<std::size_t>(pitch));
  if (code == errc::invalid_argument)
    return {invalid, code};
  if (code == errc::cancelled)
    return {transfer_issue::closed, code};
  if (code != errc::success) {
    auto issue = op->commands().rejection;
    return {issue, issue == transfer_issue::busy ? errc::pending : code};
  }
  --left.operations;
  left.bytes -= logical;
  return {};
}
caors::errc transfer(recording* op, const resource_id* src, std::uint64_t start, resource_id dst,
                     std::uint64_t offset, std::uint64_t size) noexcept {
  using caors::errc;
  if (!op || !size || ((start | offset | size) & 3u) || (src && *src == dst))
    return errc::invalid_argument;
  if (op->stopped.load())
    return errc::cancelled;
  auto& work = op->commands();
  if (work.active != pass_kind::outside)
    return errc::invalid_argument;
#if defined(__cpp_exceptions)
  try {
#endif
    work.uses.emplace_back();
#if defined(__cpp_exceptions)
  } catch (...) {
    return errc::out_of_memory;
  }
#endif
  auto& use = work.uses.back();
  auto valid = [size](const retained& r, buffer_usage usage, std::uint64_t base) {
    return !r->mapping && r->kind == request_stage::buffer &&
           (r->desc.usage | usage) == r->desc.usage && base <= r->desc.size &&
           size <= r->desc.size - base;
  };
  auto a = std::bit_cast<resources::ref>(src ? *src : dst);
  auto b = std::bit_cast<resources::ref>(dst);
  bool ok = op->table->retain_pair(a, b, [&](const retained& from, const retained& to) {
    if (op->stopped.load() || !valid(to, buffer_usage::copy_dst, offset))
      return false;
    if (src) {
      if (!valid(from, buffer_usage::copy_src, start))
        return false;
      use.source = from;
    }
    use.target = to;
    return true;
  });
  if (!ok) {
    work.uses.pop_back();
    return errc::invalid_argument;
  }
  use.start = start;
  use.offset = offset;
  use.size = size;
  work.encode(use, start);
  return errc::success;
}

namespace {
using caors::errc;
using enum pass_action;
bool compatible_group(const retained& pipeline, const retained& group) noexcept {
  auto& layouts = pipeline->bindings->dependencies.front()->bindings->dependencies;
  if (layouts.size() != 1 || layouts.front() != group->parent)
    return false;
  auto& fields = group->parent->bindings->fields;
  auto& buffers = group->bindings->dependencies;
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (buffers[i]->kind != request_stage::buffer)
      return false;
    // 首版保守拒绝同一缓冲区同时写入和别名访问。
    for (std::size_t j = 0; j < i; ++j)
      if (buffers[i] == buffers[j] && (fields[i].kind == binding_kind::storage_buffer ||
                                       fields[j].kind == binding_kind::storage_buffer))
        return false;
  }
  return true;
}
bool render_group(const resource_record& target, const retained& group) {
  if (!group || group->kind != request_stage::bind_group)
    return false;
  auto& fields = group->parent->bindings->fields;
  auto& deps = group->bindings->dependencies;
  for (std::size_t i = 0; i < fields.size(); ++i) {
    if (fields[i].kind == binding_kind::storage_buffer)
      return false;
    if (fields[i].kind != binding_kind::texture)
      continue;
    auto& sample = *deps[i];
    // 附件只写一级，采样可能访问视图中任意一级。
    if (sample.parent == target.parent && sample.view.base_layer <= target.view.base_layer &&
        target.view.base_layer - sample.view.base_layer < sample.view.layer_count &&
        target.view.base_mip >= sample.view.base_mip &&
        target.view.base_mip - sample.view.base_mip < sample.view.mip_count)
      return false;
  }
  return true;
}
bool capture_geometry(recording& op, command_use& use, const geometry_input* geometry) {
  auto& layout = *use.target->bindings->pipeline;
  auto bounds = op.commands().bounds;
  use.clip = geometry && geometry->clip ? *geometry->clip : bounds;
  auto c = use.clip;
  if (!c.width || !c.height || c.x >= bounds.width || c.y >= bounds.height ||
      c.width > bounds.width - c.x || c.height > bounds.height - c.y)
    return false;
  if (!geometry)
    return layout.streams.empty();
  auto& in = *geometry;
  if (!in.vertex_count || !in.instances || !in.count || in.streams.empty() ||
      in.streams.size() != layout.streams.size() || in.count - 1 > UINT32_MAX - in.first)
    return false;
  auto range = [&](draw_range& out, buffer_ref ref, buffer_usage usage, std::uint64_t offset,
                   std::uint32_t first, std::uint32_t count, std::uint32_t stride,
                   std::uint32_t end) {
    auto b = op.table->retain(std::bit_cast<resources::ref>(ref));
    if (!b || b->kind != request_stage::buffer || (b->desc.usage | usage) != b->desc.usage ||
        offset > b->desc.size)
      return false;
    auto skip = std::uint64_t(first) * stride;
    auto size = std::uint64_t(count - 1) * stride + end;
    auto available = b->desc.size - offset;
    if (skip > available || size > available - skip)
      return false;
    out = {std::move(b), offset, offset + skip, size};
    return true;
  };
  if (in.indices) {
    auto& idx = *in.indices;
    auto width = index_format_size(idx.format);
    if (!width)
      return false;
    if (idx.offset % width || !range(use.indices, idx.buffer, buffer_usage::index, idx.offset,
                                     in.first, in.count, width, width))
      return false;
    use.index_type = idx.format;
  } else if (in.first >= in.vertex_count || in.count > in.vertex_count - in.first)
    return false;
  use.streams.resize(in.streams.size());
  for (std::size_t i = 0; i < in.streams.size(); ++i) {
    auto& src = in.streams[i];
    auto& stream = layout.streams[i];
    auto first = stream.per_instance || in.indices ? 0u : in.first;
    auto count = stream.per_instance ? in.instances : in.indices ? in.vertex_count : in.count;
    if (src.offset % 4 || !range(use.streams[i], src.buffer, buffer_usage::vertex, src.offset,
                                 first, count, stream.stride, layout.ends[i]))
      return false;
  }
  return true;
}
bool capture(recording& op, command_use& use, pass_action action, resource_id first,
             resource_id second, bool depth_only) noexcept {
  auto a = std::bit_cast<resources::ref>(first);
  auto b =
      action == dispatch && second != resource_id{} ? std::bit_cast<resources::ref>(second) : a;
  return op.table->retain_pair(a, b, [&](const retained& object, const retained& group) {
    if (op.stopped.load())
      return false;
    if (action == draw) {
      if (object->kind != request_stage::graphics_pipeline ||
          object->image.format != op.commands().attachment_format ||
          (object->bindings->pipeline->depth.compare != compare_mode::disabled) !=
              op.commands().has_depth)
        return false;
      auto declared = op.commands().render_inputs();
      auto& layouts = object->bindings->dependencies.front()->bindings->dependencies;
      if (layouts.size() != declared.size())
        return false;
      for (std::size_t i = 0; i < declared.size(); ++i)
        if (layouts[i] != declared[i]->parent)
          return false;
      use.kind = access_kind::draw;
    } else if (action == dispatch) {
      if (object->kind != request_stage::compute_pipeline)
        return false;
      if (second == resource_id{}) {
        if (!object->bindings->dependencies.front()->bindings->dependencies.empty())
          return false;
      } else {
        if (group->kind != request_stage::bind_group || !compatible_group(object, group))
          return false;
        use.source = group;
      }
      use.kind = access_kind::dispatch;
    } else {
      if (object->kind != request_stage::texture_view ||
          (object->image.format == texture_format::depth32_float) != depth_only ||
          object->view.mip_count != 1 || object->view.dimension != view_dimension::d2 ||
          (object->image.usage | texture_usage::render_attachment) != object->image.usage)
        return false;
      if (object->chain) {
        // 同一命令只能占用一个取图身份。首段必须清除，后续段只能加载同一视图。
        auto* acquired = op.commands().acquired;
        if ((acquired ? action != load || acquired != object.get() : action != clear) ||
            object->expired.load() || !object->chain->current())
          return false;
      }
      use.kind = action == load ? access_kind::load_attachment : access_kind::clear_attachment;
    }
    use.target = object;
    return true;
  });
}
}
namespace {
bool valid_marker(std::string_view label) noexcept {
  if (label.empty() || label.size() > 255)
    return false;
  while (!label.empty()) {
    auto first = static_cast<unsigned char>(label.front());
    label.remove_prefix(1);
    if (!first)
      return false;
    if (first < 0x80)
      continue;
    if (first < 0xc2 || first > 0xf4 || label.empty())
      return false;
    // 排除过长编码、代理项和超过 U+10FFFF 的码点。
    auto second = static_cast<unsigned char>(label.front());
    if ((first == 0xe0 && second < 0xa0) || (first == 0xed && second >= 0xa0) ||
        (first == 0xf0 && second < 0x90) || (first == 0xf4 && second >= 0x90))
      return false;
    for (int n = first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3; n; --n) {
      if (label.empty() || (label.front() & 0xc0) != 0x80)
        return false;
      label.remove_prefix(1);
    }
  }
  return true;
}
}

bool valid_label(std::string_view text) noexcept { return valid_marker(text); }
void name_commands(recording* op, std::string_view label, bool buffer) noexcept {
  if (GRANIT_ENABLE_GPU_DEBUG_LABELS && op && !op->stopped.load() && valid_marker(label))
    op->commands().name(label, buffer);
}
caors::errc record_marker(recording* op, std::string_view label) noexcept {
  if (!op)
    return errc::invalid_argument;
  if (op->stopped.load())
    return errc::cancelled;
  auto& work = op->commands();
  if (work.active == pass_kind::failed || !valid_marker(label))
    return errc::invalid_argument;
  work.marker(label);
  return errc::success;
}

caors::errc record_pass(recording* op, pass_action action, resource_id first, resource_id second,
                        std::uint32_t x, std::uint32_t y, std::uint32_t z,
                        std::span<const std::uint32_t> offsets, resource_id depth,
                        attachment_load depth_load, float depth_clear,
                        const geometry_input* geometry, std::string_view name,
                        std::span<const bind_group_ref> inputs) noexcept {
  if (!op)
    return errc::invalid_argument;
  if (op->stopped.load())
    return errc::cancelled;
  auto& work = op->commands();
  auto current = work.active;
  auto next = current;
  switch (action) {
  case clear:
  case load:
    if (current != pass_kind::outside)
      return errc::invalid_argument;
    if (!work.rendering || inputs.size() > work.max_bind_groups)
      return errc::unsupported;
    next = pass_kind::render;
    break;
  case compute:
    if (current != pass_kind::outside)
      return errc::invalid_argument;
    next = pass_kind::compute;
    break;
  case draw:
    if (current != pass_kind::render || !x)
      return errc::invalid_argument;
    break;
  case dispatch:
    if (current != pass_kind::compute || !x || !y || !z)
      return errc::invalid_argument;
    if (x > work.max_groups[0] || y > work.max_groups[1] || z > work.max_groups[2])
      return errc::unsupported;
    break;
  case end:
    if (op->inside_scope())
      return errc::invalid_argument;
    if (current != pass_kind::compute && current != pass_kind::render)
      return errc::invalid_argument;
    next = pass_kind::outside;
    break;
  default:
    return errc::invalid_argument;
  }
  command_use* use = nullptr;
  if (action != compute && action != end) {
    command_use pending;
    // 纯深度通道以深度视图作为主附件，复用范围、保活和初始化跟踪。
    bool depth_only = (action == clear || action == load) && first == resource_id{};
    if (depth_only) {
      if (depth == resource_id{} || depth_load > attachment_load::load ||
          !(depth_clear >= 0 && depth_clear <= 1))
        return errc::invalid_argument;
      first = depth;
      depth = {};
      action = depth_load == attachment_load::clear ? clear : load;
      pending.depth_load = depth_load;
      pending.depth_clear = depth_clear;
    }
    if (!capture(*op, pending, action, first, second, depth_only))
      return errc::invalid_argument;
    if (depth != resource_id{}) {
      if ((action != clear && action != load) || depth_load > attachment_load::load ||
          !(depth_clear >= 0 && depth_clear <= 1))
        return errc::invalid_argument;
      auto view = op->table->retain(std::bit_cast<resources::ref>(depth));
      if (!view || view->kind != request_stage::texture_view ||
          view->image.format != texture_format::depth32_float || view->view.mip_count != 1 ||
          view->view.dimension != view_dimension::d2 ||
          (view->image.usage | texture_usage::render_attachment) != view->image.usage)
        return errc::invalid_argument;
      auto extent = [](const resource_record& v) {
        return std::pair{std::max(1u, v.image.width >> v.view.base_mip),
                         std::max(1u, v.image.height >> v.view.base_mip)};
      };
      if (extent(*view) != extent(*pending.target))
        return errc::invalid_argument;
      pending.depth = std::move(view);
      pending.depth_load = depth_load;
      pending.depth_clear = depth_clear;
    }
    if (action == draw || action == dispatch) {
      auto remaining = offsets;
      for (auto& group : action == draw ? work.render_inputs() : pending.inputs()) {
        for (auto& slot : group->bindings->dynamic) {
          if (remaining.empty() || remaining.front() % slot.alignment ||
              remaining.front() > slot.maximum)
            return errc::invalid_argument;
          remaining = remaining.subspan(1);
        }
      }
      if (!remaining.empty())
        return errc::invalid_argument;
    }
#if defined(__cpp_exceptions)
    try {
#endif
      if (action == clear || action == load) {
        for (auto ref : inputs) {
          auto group = retain_group(*op->table, ref);
          if (!render_group(*pending.target, group) ||
              (pending.depth && !render_group(*pending.depth, group)))
            return errc::invalid_argument;
          if (inputs.size() == 1)
            pending.source = std::move(group);
          else
            pending.groups.push_back(std::move(group));
        }
      }
      if (action == draw && !capture_geometry(*op, pending, geometry))
        return errc::invalid_argument;
      if (!offsets.empty())
        pending.offsets.assign(offsets.begin(), offsets.end());
      use = &work.uses.emplace_back(std::move(pending));
#if defined(__cpp_exceptions)
    } catch (...) {
      return errc::out_of_memory;
    }
#endif
  }
  if (action == clear || action == load) {
    if (use->target->chain)
      work.acquired = use->target.get();
    bool depth_only = use->target->image.format == texture_format::depth32_float;
    work.has_depth = depth_only || bool(use->depth);
    work.attachment_format = depth_only ? texture_format::none : use->target->image.format;
    auto mip = use->target->view.base_mip;
    work.bounds = {0, 0, std::max(1u, use->target->image.width >> mip),
                   std::max(1u, use->target->image.height >> mip)};
    work.render_start = work.uses.size() - 1;
  }
#ifdef CAORS_PROFILE_TRACY
  CAORS_PROFILE_SCOPE("render.pass.record");
#endif
  if (current == pass_kind::outside) {
    auto kind = next == pass_kind::compute ? profile_kind::compute : profile_kind::render;
    if (!valid_marker(name))
      name = next == pass_kind::compute ? "Compute" : "Render";
    work.samples.pass = work.start_sample(kind, name);
    if (work.samples.pass)
      work.samples.current = work.samples.pass;
    else
      work.prepare_custom();
    work.group(name, true);
  }
  if (!work.pass(action, use, x, y, z)) {
    work.active = pass_kind::failed;
    return errc::backend_failure;
  }
  if (action == end) {
    work.group({}, false);
    if (work.samples.pass) {
      work.stamp(work.samples.pass, false);
      work.samples.pass = 0;
      work.samples.current = op->outer_sample();
    }
  }
  work.active = next;
  return errc::success;
}

// 按队列实际提交顺序构造候选。录制线程不访问设备的已调度范围。
class access_candidate {
  using ranges = caors::vector<initialized_range>;
  caors::map<resource_record*, ranges> changed;
  bool readable(const retained& r, std::uint64_t start, std::uint64_t size) const {
    auto it = changed.find(r.get());
    const auto& valid = it == changed.end() ? r->scheduled : it->second;
    return std::ranges::any_of(
        valid, [&](auto span) { return span.begin <= start && start + size <= span.end; });
  }
  // 通道开始时只检查静态输入。动态区间由各次绘制或分派选择。
  bool static_ready(const resource_record& inputs) const {
    auto& group = *inputs.bindings;
    auto& fields = inputs.parent->bindings->fields;
    for (std::size_t i = 0; i < group.entries.size(); ++i) {
      auto& obj = group.dependencies[i];
      if (obj->kind == request_stage::texture_view) {
        // 每层独立检查选中的 mip，不能把层间未选中的级别误算进来。
        for (std::uint32_t layer = 0; layer < obj->view.layer_count; ++layer) {
          auto index = std::uint64_t(obj->view.base_layer + layer) * obj->image.mip_levels +
                       obj->view.base_mip;
          if (!readable(obj->parent, index, obj->view.mip_count))
            return false;
        }
      } else if (obj->kind == request_stage::buffer && !fields[i].dynamic &&
                 !readable(obj, group.entries[i].offset, group.entries[i].size))
        return false;
    }
    return true;
  }
  bool dynamic_ready(const resource_record& inputs, std::span<const std::uint32_t> offsets) const {
    auto& group = *inputs.bindings;
    for (std::size_t i = 0; i < offsets.size(); ++i) {
      auto slot = group.dynamic[i].index;
      auto& entry = group.entries[slot];
      if (!readable(group.dependencies[slot], entry.offset + offsets[i], entry.size))
        return false;
    }
    return true;
  }
  void write(const retained& r, std::uint64_t start, std::uint64_t size) {
    auto& valid = changed.try_emplace(r.get(), r->scheduled).first->second;
    initialized_range range{start, start + size};
    auto i = valid.begin();
    while (i != valid.end() && i->end < start)
      ++i;
    auto last = i;
    while (last != valid.end() && last->begin <= range.end) {
      range.begin = std::min(range.begin, last->begin);
      range.end = std::max(range.end, last->end);
      ++last;
    }
    valid.insert(valid.erase(i, last), range);
  }

public:
  bool prepare(const recorded_work& work) {
    std::span<const retained> inputs;
    for (auto& use : work.uses) {
      switch (use.kind) {
      case access_kind::read_buffer:
        if (!readable(use.target, use.offset, use.size))
          return false;
        break;
      case access_kind::upload:
      case access_kind::transfer:
        if (use.source && !readable(use.source, use.start, use.size))
          return false;
        write(use.target, use.offset, use.size);
        break;
      case access_kind::upload_texture: {
        auto index =
            std::uint64_t(use.region.layer) * use.target->image.mip_levels + use.region.mip;
        if (use.initializing) {
          const auto height = std::max(1u, use.target->image.height >> use.region.mip);
          if (use.region.y + use.region.height < height)
            break;
        } else if (!use.complete && !readable(use.target, index, 1))
          return false;
        write(use.target, index, 1);
        break;
      }
      case access_kind::read_texture:
      case access_kind::clear_attachment:
      case access_kind::load_attachment: {
        if (use.depth) {
          auto& z = *use.depth;
          auto sub = std::uint64_t(z.view.base_layer) * z.image.mip_levels + z.view.base_mip;
          if (use.depth_load == attachment_load::clear)
            write(z.parent, sub, 1);
          else if (!readable(z.parent, sub, 1))
            return false;
        }
        inputs = use.inputs();
        for (auto& group : inputs)
          if (!static_ready(*group))
            return false;
        auto& view = *use.target;
        auto index =
            std::uint64_t(view.view.base_layer) * view.image.mip_levels + view.view.base_mip;
        if (use.kind != access_kind::clear_attachment && !readable(view.parent, index, 1))
          return false;
        if (use.kind == access_kind::clear_attachment)
          write(view.parent, index, 1);
        break;
      }
      case access_kind::dispatch: {
        // 可写 Storage 也可能先读，只靠分派不能证明完整覆盖。
        if (use.source && (!static_ready(*use.source) || !dynamic_ready(*use.source, use.offsets)))
          return false;
        break;
      }
      case access_kind::draw:
        for (auto& stream : use.streams)
          if (!readable(stream.buffer, stream.begin, stream.size))
            return false;
        if (use.indices.buffer &&
            !readable(use.indices.buffer, use.indices.begin, use.indices.size))
          return false;
        {
          std::span<const std::uint32_t> offsets = use.offsets;
          for (auto& group : inputs) {
            auto count = group->bindings->dynamic.size();
            if (!dynamic_ready(*group, offsets.first(count)))
              return false;
            offsets = offsets.subspan(count);
          }
        }
        break;
      }
    }
    return true;
  }
  void commit() noexcept {
    for (auto& [obj, valid] : changed)
      obj->scheduled.swap(valid);
  }
};
}
namespace granit::gpu {
debug_region::debug_region(detail::recording* op, std::string_view label, bool execution) noexcept {
  if (!op || op->stopped.load() || !detail::valid_marker(label))
    return;
  auto& work = op->commands();
  if (work.active == detail::pass_kind::failed)
    return;
  if (execution && (op->top || work.active != detail::pass_kind::outside))
    return;
  execution_ = execution;
  if (execution && work.samples.owner && work.samples.owner->enabled.load()) {
    auto& p = *work.samples.owner;
    std::lock_guard lock(p.mutex);
    if (p.sequence != UINT64_MAX)
      work.samples.execution = ++p.sequence;
  }
  owner_ = op;
  previous_ = std::exchange(op->top, this);
  inside_ = work.active != detail::pass_kind::outside;
  sample_ =
      work.start_sample(execution ? profile_kind::execution : profile_kind::custom_scope, label);
  if (sample_)
    work.samples.current = sample_;
  work.group(label, true);
}
debug_region::~debug_region() {
  if (!owner_)
    return;
  auto& work = owner_->commands();
  if (owner_->top != this || inside_ != (work.active != detail::pass_kind::outside) ||
      work.active == detail::pass_kind::failed) {
    work.active = detail::pass_kind::failed;
    owner_->detach();
    return;
  }
  owner_->top = previous_;
  if (execution_)
    work.samples.execution = 0;
  work.group({}, false);
  if (sample_) {
    work.stamp(sample_, false);
    work.samples.current = owner_->outer_sample();
  }
}
submit_receipt queue::submit(command_buffer& commands) const noexcept {
#ifdef CAORS_PROFILE_TRACY
  CAORS_PROFILE_SCOPE("gpu.submit");
#endif
  auto reject = [](submit_issue issue, submit_status status = submit_status::rejected_reusable) {
    using caors::errc;
    auto code = errc::invalid_argument;
    switch (issue) {
    case submit_issue::closed:
      code = errc::cancelled;
      break;
    case submit_issue::capacity:
      code = errc::pending;
      break;
    case submit_issue::allocation_failed:
      code = errc::out_of_memory;
      break;
    case submit_issue::backend_failure:
    case submit_issue::device_lost:
    case submit_issue::admission_unknown:
    case submit_issue::sequence_exhausted:
      code = errc::backend_failure;
      break;
    default:
      break;
    }
    return submit_receipt{status, {}, issue, caors::error{code}};
  };
  auto* op = commands.ptr_;
  if (!op)
    return reject(submit_issue::empty_command, submit_status::rejected_consumed);
  if (!link_.owns(op))
    return reject(submit_issue::wrong_queue);
  if (op->stopped.load())
    return reject(submit_issue::closed);
  auto* image = op->commands().acquired;
  if (image && (image->expired.load() || !image->chain->current())) {
    commands.reset();
    return reject(submit_issue::expired_image, submit_status::rejected_consumed);
  }
  detail::access_candidate candidate;
#if defined(__cpp_exceptions)
  try {
#endif
    if (!candidate.prepare(op->commands()))
      return reject(submit_issue::uninitialized_read);
#if defined(__cpp_exceptions)
  } catch (...) {
    return reject(submit_issue::allocation_failed);
  }
#endif
  bool download = bool(op->commands().output);
  auto receipt = detail::timeline::submit(*this, op->work);
  if (!receipt.decision.command_consumed)
    return reject(receipt.issue);
  commands.reset();
  if (receipt.decision.status == detail::admission::accepted) {
    candidate.commit();
    if (image) {
      image->rendered = receipt.observer->point();
      image->expired.store(true);
    }
    submit_receipt answer{submit_status::accepted, receipt.observer};
    if (download)
      answer.download = readback(*receipt.observer);
    return answer;
  }
  if (receipt.decision.status == detail::admission::indeterminate)
    return reject(receipt.issue, submit_status::indeterminate);
  return reject(receipt.issue, submit_status::rejected_consumed);
}
}
