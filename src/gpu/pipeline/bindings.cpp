// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "pipeline/bindings.h"
#include "pipeline/pipeline_cache.h"
#include "shader/interface.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <granit/gpu/shader_library.h>

namespace granit::gpu::detail {
struct binding_access {
  static retained get(resources& table, resource_id id, request_stage kind) {
    auto obj = table.retain(std::bit_cast<resources::ref>(id));
    return obj && obj->kind == kind ? obj : nullptr;
  }
  static retained get(resources& table, const binding& value) {
    return get(table, value.id_, value.type_);
  }
  template <request_stage Stage> static retained get(resources& table, resource_ref<Stage> ref) {
    return get(table, ref.id_, Stage);
  }
};

retained retain_group(resources& table, bind_group_ref ref) noexcept {
  return binding_access::get(table, ref);
}

namespace {
using enum binding_kind;
using caors::errc;
constexpr auto invalid = errc::invalid_argument;
// 分别累计每阶段、整条管线和动态绑定数量。同一布局占用多个组时分别计入。
struct budget {
  std::uint32_t total[4]{}, dynamic[2]{}, stage[std::size(stages)][4]{}, all[std::size(stages)]{};
  errc add(const binding_limits& caps, const binding_layout& field) {
    if (!valid_binding(field.kind) || !valid_sampling(field.kind, field.sampling) ||
        !visible(field.visibility))
      return invalid;
    auto index = category(field.kind);
    if (index >= 2 && (field.min_size || field.dynamic))
      return invalid;
    if (field.kind == storage_buffer && field.visibility.contains(shader_stage::vertex))
      return invalid;
    if (field.binding >= caps.bindings || (index < 2 && field.min_size > caps.range[index]))
      return errc::unsupported;
    if (field.dynamic) {
      if (++dynamic[index] > caps.dynamic[index])
        return errc::unsupported;
    } else if (++total[index] > caps.total[index])
      return errc::unsupported;
    for (unsigned i = 0; i < std::size(stages); ++i) {
      if (!field.visibility.contains(stages[i]))
        continue;
      if (++stage[i][index] > caps.stage[index] || ++all[i] > caps.stage_resources)
        return errc::unsupported;
    }
    return errc::success;
  }
};
bool matches(const binding_limits& caps, const binding_layout& field, const binding& value,
             const resource_record& obj) {
  auto index = category(field.kind);
  if (!valid_binding(field.kind) || (index >= 2 && (value.offset || value.size)))
    return false;
  if (index == 3)
    return valid_sample(obj, request_stage::sampler, field.sampling);
  if (index == 2)
    return valid_sample(obj, request_stage::texture_view, field.sampling);
  if (obj.kind != request_stage::buffer)
    return false;
  auto usage = index == 0 ? buffer_usage::uniform : buffer_usage::storage;
  return (obj.desc.usage | usage) == obj.desc.usage && value.size && value.size >= field.min_size &&
         value.size <= caps.range[index] && value.offset % caps.alignment[index] == 0 &&
         (!index || value.size % 4 == 0) && value.offset <= obj.desc.size &&
         value.size <= obj.desc.size - value.offset;
}
}
caors::errc check_shader_bindings(const binding_limits& caps,
                                  std::span<const reflected_entry> entries) noexcept {
  const bool compute = entries.size() == 1 && entries.front().stage == shader_stage::compute;
  if (!compute) {
    if (entries.size() != 2 ||
        !((entries[0].stage == shader_stage::vertex &&
           entries[1].stage == shader_stage::fragment) ||
          (entries[1].stage == shader_stage::vertex && entries[0].stage == shader_stage::fragment)))
      return invalid;
    if (!caps.pipeline.graphics)
      return errc::unsupported;
  }
  budget counts;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto& entry = entries[i];
    for (std::size_t j = 0; j < entry.bindings.size(); ++j) {
      const auto& b = entry.bindings[j];
      auto same = [&](const shader_binding& other) {
        return b.group == other.group && b.binding == other.binding;
      };
      if (b.visibility != entry.stage || !valid_binding(b.kind) ||
          std::ranges::any_of(entry.bindings.first(j), same))
        return invalid;
      if (b.group >= caps.groups || (compute ? b.group != 0 || !buffer_binding(b.kind)
                                             : b.group >= caps.pipeline.max_bind_groups ||
                                                   b.kind == binding_kind::storage_buffer))
        return errc::unsupported;
      binding_layout field{b.binding, b.kind, b.visibility, b.min_size, false, b.sampling};
      // 同一物理槽只计一次布局总量，同时计入两个阶段的可见额度。
      if (!compute) {
        auto other = entries[1 - i].bindings;
        auto match = std::ranges::find_if(other, same);
        if (match != other.end()) {
          if (match->kind != b.kind || match->sampling != b.sampling)
            return invalid;
          if (i)
            continue;
          field.visibility = shader_stage::vertex | shader_stage::fragment;
          field.min_size = std::max(b.min_size, match->min_size);
        }
      }
      auto result = counts.add(caps, field);
      if (result != errc::success)
        return result;
    }
  }
  return errc::success;
}
bool compatible(const binding_data& data, const shader_binding& req) {
  if (req.group >= data.dependencies.size() || !visible(req.visibility))
    return false;
  const auto& fields = data.dependencies[req.group]->bindings->fields;
  for (auto& field : fields) {
    if (field.binding != req.binding)
      continue;
    if (field.kind != req.kind || field.sampling != req.sampling ||
        (field.visibility | req.visibility) != field.visibility)
      return false;
    return req.min_size == 0 || (buffer_binding(req.kind) && field.min_size >= req.min_size);
  }
  return false;
}

std::uint64_t layout_hash(const resource_record& layout) noexcept {
  // 逐字段混合，不读取填充字节，也不使用公开身份或对象地址。
  std::uint64_t hash = static_cast<std::uint64_t>(layout.kind);
  auto mix = [&](std::uint64_t value) {
    hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
  };
  auto fields = [&](const binding_data& data) {
    mix(data.fields.size());
    for (auto& field : data.fields) {
      mix(field.binding);
      mix(static_cast<unsigned>(field.kind));
      mix(static_cast<unsigned>(field.visibility));
      mix(field.min_size);
      mix(field.dynamic);
      mix(static_cast<unsigned>(field.sampling.dimension));
      mix(static_cast<unsigned>(field.sampling.sample_type));
      mix(static_cast<unsigned>(field.sampling.sampler));
    }
  };
  fields(*layout.bindings);
  mix(layout.bindings->dependencies.size());
  for (auto& group : layout.bindings->dependencies)
    fields(*group->bindings);
  return hash;
}

namespace {
std::uint64_t pipeline_hash(const resource_record& record) {
  auto& deps = record.bindings->dependencies;
  auto& state = *record.bindings->pipeline;
  auto hash = layout_hash(*deps.front());
  auto mix = [&](std::uint64_t value) {
    hash ^= value + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
  };
  mix(static_cast<unsigned>(record.kind));
  mix(static_cast<unsigned>(record.image.format));
  for (auto& stream : state.streams) {
    mix(stream.stride);
    mix(stream.per_instance);
  }
  for (auto& a : state.attributes) {
    mix(a.location);
    mix(a.stream);
    mix(a.offset);
    mix(static_cast<unsigned>(a.format));
  }
  mix(state.samples);
  mix(static_cast<unsigned>(state.depth.compare));
  mix(state.depth.write);
  mix(static_cast<unsigned>(state.blend));
  mix(static_cast<unsigned>(state.raster.cull));
  mix(static_cast<unsigned>(state.raster.front));
  mix(static_cast<std::uint32_t>(state.raster.bias.constant));
  mix(std::hash<float>{}(state.raster.bias.slope_scale));
  mix(std::hash<float>{}(state.raster.bias.clamp));
  mix(std::hash<std::string_view>{}(state.entry));
  mix(std::hash<std::string_view>{}(state.fragment));
  for (auto& stage : state.constants) {
    mix(stage.size());
    for (auto c : stage) {
      mix(c.id);
      mix(static_cast<std::uint32_t>(c.value));
    }
  }
  for (std::size_t i = 1; i < deps.size(); ++i)
    mix(deps[i]->source->hash);
  return hash;
}

bool equivalent(const resource_record& left, const resource_record& right) {
  if (left.kind != right.kind)
    return false;
  if (left.kind == request_stage::shader_module)
    return *left.source == *right.source;
  auto& a = *left.bindings;
  auto& b = *right.bindings;
  if (a.pipeline) {
    // 布局已在本设备按完整结构合并。不同模块也可能携带相同代码。
    if (left.image.format != right.image.format || *a.pipeline != *b.pipeline ||
        a.dependencies.front() != b.dependencies.front())
      return false;
    for (std::size_t i = 1; i < a.dependencies.size(); ++i) {
      auto& x = a.dependencies[i];
      auto& y = b.dependencies[i];
      if (x != y && *x->source != *y->source)
        return false;
    }
    return true;
  }
  auto same_group = [](const retained& x, const retained& y) {
    return x->bindings->fields == y->bindings->fields;
  };
  return a.fields == b.fields && std::ranges::equal(a.dependencies, b.dependencies, same_group);
}
}

bool pipeline_cache::reuse_or_track(std::uint64_t hash, retained& candidate) {
  // 仅在索引增长时清理冷桶，避免每次请求遍历设备的所有记录。
  if (buckets_.size() >= next_sweep_) {
    std::erase_if(buckets_, [](auto& item) {
      return std::ranges::all_of(item.second, [](auto& weak) { return weak.expired(); });
    });
    next_sweep_ = buckets_.size() * 2 + 64;
  }
  auto& candidates = buckets_[hash];
  for (auto it = candidates.begin(); it != candidates.end();) {
    auto old = it->lock();
    if (!old || !old->native || old->native->lost || old->native->code != errc::success) {
      it = candidates.erase(it);
      continue;
    }
    ++it;
    if (equivalent(*old, *candidate)) {
      candidate = std::move(old);
      return true;
    }
  }
  candidates.emplace_back(candidate);
  return false;
}

caors::errc prepare_bindings(native_task& task, resources& table,
                             std::unique_ptr<pipeline_cache>& cache, const resource_params& params,
                             retained& record) {
  const auto caps = query_binding_limits(task);
  auto kind = record->kind;
  record->bindings = std::make_unique<binding_data>();
  auto& data = *record->bindings;
  if (kind == request_stage::graphics_pipeline || kind == request_stage::compute_pipeline) {
    const bool graphics = kind == request_stage::graphics_pipeline;
    if (graphics) {
      const auto& raster = params.raster;
      const auto bias = raster.bias;
      if (raster.cull > cull_mode::back || raster.front > front_face::clockwise ||
          !std::isfinite(bias.slope_scale) || !std::isfinite(bias.clamp) ||
          (params.depth.compare == compare_mode::disabled && bias != depth_bias{}))
        return invalid;
      if (bias.clamp != 0 && !caps.pipeline.depth_bias_clamp)
        return errc::unsupported;
    }
    if (graphics &&
        (params.samples != 1 || params.blend > blend_mode::premultiplied_over ||
         params.depth.compare > compare_mode::always ||
         (params.depth.compare == compare_mode::disabled && params.depth.write) ||
         (params.color == texture_format::none ? params.depth.compare == compare_mode::disabled ||
                                                     params.blend != blend_mode::replace
                                               : !is_color_format(params.color))))
      return errc::unsupported;
    auto layout = binding_access::get(table, params.layout);
    if (!layout)
      return invalid;
    const auto& groups = layout->bindings->dependencies;
    if ((graphics && !caps.pipeline.graphics) ||
        groups.size() > (graphics ? caps.pipeline.max_bind_groups : 1u))
      return errc::unsupported;
    for (auto& group : groups) {
      for (auto& field : group->bindings->fields) {
        if (field.dynamic && !caps.pipeline.dynamic_offsets)
          return errc::unsupported;
        if (graphics ? field.kind == binding_kind::storage_buffer : !buffer_binding(field.kind))
          return errc::unsupported;
      }
    }
    data.dependencies.push_back(layout);
    auto add = [&](shader_entry entry) {
      auto module = binding_access::get(table, entry.module);
      if (!module || entry.name.empty() || entry.name.find('\0') != std::string_view::npos)
        return false;
      data.dependencies.push_back(module);
      return true;
    };
    if (!add(params.entry) || (graphics && !add(params.fragment)))
      return invalid;
    data.pipeline = std::make_unique<pipeline_state>();
    data.pipeline->entry = params.entry.name;
    if (graphics)
      data.pipeline->fragment = params.fragment.name;
    data.pipeline->samples = params.samples;
    data.pipeline->depth = params.depth;
    data.pipeline->blend = params.blend;
    data.pipeline->raster = params.raster;
    auto& state = *data.pipeline;
    // 在查找在途请求前规范化，两个后端共用同一份有序数据。
    if (graphics) {
      auto copy = [](auto input, auto& out) {
        if (input.size() > 65536)
          return false;
        out.assign(input.begin(), input.end());
        std::ranges::sort(out, {}, &pipeline_constant::id);
        return out.empty() ||
               (out.back().id <= 65535 &&
                std::ranges::adjacent_find(out, {}, &pipeline_constant::id) == out.end());
      };
      if (!copy(params.specialization.vertex, state.constants[0]) ||
          !copy(params.specialization.fragment, state.constants[1]))
        return invalid;
    }
    auto [streams, attrs] = params.vertices;
    if (streams.size() > state.ends.size() || attrs.size() > 16)
      return errc::unsupported;
    unsigned used = 0;
    for (auto& a : attrs) {
      auto bytes = vertex_format_size(a.format);
      if (a.stream >= streams.size() || a.location >= 16 || (used & (1u << a.location)) ||
          a.offset % 4 || !bytes)
        return invalid;
      auto stride = streams[a.stream].stride;
      if (stride > 2048 || stride % 4 || a.offset > stride || bytes > stride - a.offset)
        return invalid;
      state.ends[a.stream] = std::max(state.ends[a.stream], a.offset + bytes);
      used |= 1u << a.location;
    }
    for (std::size_t i = 0; i < streams.size(); ++i)
      if (!state.ends[i])
        return invalid;
    state.streams.assign(streams.begin(), streams.end());
    state.attributes.assign(attrs.begin(), attrs.end());
    std::ranges::sort(state.attributes, {}, &vertex_attribute::location);
    if (!cache)
      cache = std::make_unique<pipeline_cache>();
    if (cache->reuse_or_track(pipeline_hash(*record), record))
      return errc::success;
    record->native.reset(create_pipeline(task, *record, params));
    return errc::success;
  }
  budget counts;
  if (kind == request_stage::bind_group_layout) {
    if (params.count > caps.bindings)
      return errc::unsupported;
    if (params.count)
      data.fields.assign(params.fields, params.fields + params.count);
    std::ranges::sort(data.fields, {}, &binding_layout::binding);
    for (std::size_t i = 0; i < data.fields.size(); ++i) {
      auto& field = data.fields[i];
      if (i && field.binding == data.fields[i - 1].binding)
        return invalid;
      auto result = counts.add(caps, field);
      if (result != errc::success)
        return result;
    }
  } else if (kind == request_stage::bind_group) {
    record->parent = binding_access::get(table, params.parent, request_stage::bind_group_layout);
    if (!record->parent)
      return invalid;
    auto& fields = record->parent->bindings->fields;
    if (params.count != fields.size())
      return invalid;
    if (params.count)
      data.entries.assign(params.entries, params.entries + params.count);
    std::ranges::sort(data.entries, {}, &binding::number);
    for (std::size_t i = 0; i < fields.size(); ++i) {
      auto& value = data.entries[i];
      auto obj = binding_access::get(table, value);
      if (value.number != fields[i].binding || !obj || !matches(caps, fields[i], value, *obj))
        return invalid;
      if (fields[i].dynamic) {
        auto alignment = caps.alignment[fields[i].kind == binding_kind::uniform_buffer ? 0 : 1];
        data.dynamic.push_back({i, alignment, obj->desc.size - value.offset - value.size});
      }
      data.dependencies.push_back(std::move(obj));
    }
  } else {
    if (params.count > caps.groups)
      return errc::unsupported;
    for (std::size_t i = 0; i < params.count; ++i) {
      auto layout = binding_access::get(table, params.groups[i]);
      if (!layout)
        return invalid;
      for (auto& field : layout->bindings->fields) {
        auto result = counts.add(caps, field);
        if (result != errc::success)
          return result;
      }
      data.dependencies.push_back(std::move(layout));
    }
    for (std::size_t i = 0; i < params.requirement_count; ++i)
      if (!compatible(data, params.requirements[i]))
        return invalid;
  }
  if (kind != request_stage::bind_group) {
    if (!cache)
      cache = std::make_unique<pipeline_cache>();
    if (cache->reuse_or_track(layout_hash(*record), record))
      return errc::success;
  }
  record->native.reset(create_bindings(task, *record));
  return record->native ? errc::success : errc::out_of_memory;
}
} // namespace granit::gpu::detail
