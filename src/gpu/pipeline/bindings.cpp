// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "pipeline/bindings.h"
#include "pipeline/layout_cache.h"
#include <algorithm>
#include <bit>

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

namespace {
using enum binding_kind;
using caors::errc;
constexpr auto invalid = errc::invalid_argument;
bool visible(shader_stage stage) {
  const auto bits = static_cast<unsigned>(stage);
  return bits && !(bits & ~7u);
}
unsigned category(binding_kind kind) {
  if (kind == uniform_buffer)
    return 0;
  if (kind == read_only_storage || kind == storage_buffer)
    return 1;
  return kind == texture_2d ? 2 : 3;
}
// 分别累计每阶段、整条管线和动态绑定数量。同一布局占用多个组时分别计入。
struct budget {
  std::uint32_t total[4]{}, dynamic[2]{}, stage[3][4]{}, all[3]{};
  errc add(const binding_limits& caps, const binding_layout& field) {
    if (field.kind > binding_kind::sampler || !visible(field.visibility))
      return invalid;
    auto index = category(field.kind);
    if (index >= 2 && (field.min_size || field.dynamic))
      return invalid;
    if (field.kind == storage_buffer && (static_cast<unsigned>(field.visibility) & 1u))
      return invalid;
    if (field.binding >= caps.bindings || (index < 2 && field.min_size > caps.range[index]))
      return errc::unsupported;
    if (field.dynamic) {
      if (++dynamic[index] > caps.dynamic[index])
        return errc::unsupported;
    } else if (++total[index] > caps.total[index])
      return errc::unsupported;
    for (unsigned i = 0; i < 3; ++i) {
      if (!(static_cast<unsigned>(field.visibility) & (1u << i)))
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
  if (index >= 2 && (value.offset || value.size))
    return false;
  if (index == 3)
    return obj.kind == request_stage::sampler && obj.sampling.compare == compare_mode::disabled;
  if (index == 2)
    return obj.kind == request_stage::texture_view && obj.view.layer_count == 1 &&
           (obj.image.usage | texture_usage::sampled) == obj.image.usage;
  if (obj.kind != request_stage::buffer)
    return false;
  auto usage = index == 0 ? buffer_usage::uniform : buffer_usage::storage;
  return (obj.desc.usage | usage) == obj.desc.usage && value.size && value.size >= field.min_size &&
         value.size <= caps.range[index] && value.offset % caps.alignment[index] == 0 &&
         (!index || value.size % 4 == 0) && value.offset <= obj.desc.size &&
         value.size <= obj.desc.size - value.offset;
}
}
bool compatible(const binding_data& data, const shader_binding& req) {
  if (req.group >= data.dependencies.size() || !visible(req.visibility))
    return false;
  const auto& fields = data.dependencies[req.group]->bindings->fields;
  for (auto& field : fields) {
    if (field.binding != req.binding)
      continue;
    if (field.kind != req.kind || (field.visibility | req.visibility) != field.visibility)
      return false;
    return req.min_size == 0 || (category(req.kind) < 2 && field.min_size >= req.min_size);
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
    }
  };
  fields(*layout.bindings);
  mix(layout.bindings->dependencies.size());
  for (auto& group : layout.bindings->dependencies)
    fields(*group->bindings);
  return hash;
}

bool layout_cache::reuse_or_track(std::uint64_t hash, retained& layout) {
  // 仅在索引增长时清理冷桶，避免每次请求遍历设备的所有布局。
  if (buckets_.size() >= next_sweep_) {
    std::erase_if(buckets_, [](auto& item) {
      return std::ranges::all_of(item.second, [](auto& weak) { return weak.expired(); });
    });
    next_sweep_ = buckets_.size() * 2 + 64;
  }
  auto& candidates = buckets_[hash];
  const auto& key = *layout->bindings;
  for (auto it = candidates.begin(); it != candidates.end();) {
    auto old = it->lock();
    if (!old || !old->native || old->native->lost || old->native->code != errc::success) {
      it = candidates.erase(it);
      continue;
    }
    ++it;
    if (old->kind != layout->kind)
      continue;
    const auto& data = *old->bindings;
    auto same_group = [](const retained& a, const retained& b) {
      return a->bindings->fields == b->bindings->fields;
    };
    if (data.fields == key.fields &&
        std::ranges::equal(data.dependencies, key.dependencies, same_group)) {
      layout = std::move(old);
      return true;
    }
  }
  candidates.emplace_back(layout);
  return false;
}

caors::errc prepare_bindings(native_task& task, resources& table,
                             std::unique_ptr<layout_cache>& cache, const resource_params& params,
                             retained& record) {
  const auto caps = query_binding_limits(task);
  auto kind = record->kind;
  record->bindings = std::make_unique<binding_data>();
  auto& data = *record->bindings;
  if (kind == request_stage::graphics_pipeline || kind == request_stage::compute_pipeline) {
    const bool graphics = kind == request_stage::graphics_pipeline;
    if (graphics && (params.samples != 1 || params.color > texture_format::bgra8_unorm))
      return errc::unsupported;
    auto layout = binding_access::get(table, params.layout);
    if (!layout)
      return invalid;
    const auto& groups = layout->bindings->dependencies;
    if ((graphics && !caps.pipeline.graphics) || groups.size() > caps.pipeline.max_bind_groups)
      return errc::unsupported;
    for (auto& group : groups) {
      for (auto& field : group->bindings->fields) {
        if (field.dynamic && !caps.pipeline.dynamic_offsets)
          return errc::unsupported;
        if (graphics ? field.kind == binding_kind::storage_buffer : category(field.kind) >= 2)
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
      cache = std::make_unique<layout_cache>();
    if (cache->reuse_or_track(layout_hash(*record), record))
      return errc::success;
  }
  record->native.reset(create_bindings(task, *record));
  return record->native ? errc::success : errc::out_of_memory;
}
} // namespace granit::gpu::detail
