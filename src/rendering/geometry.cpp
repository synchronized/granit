// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "animation_access.h"
#include <algorithm>
#include <caors/containers/vector.h>
#include <granit/rendering/geometry.h>

namespace granit::rendering {
namespace {
auto invalid() { return caors::unexpected{caors::error{caors::errc::invalid_argument}}; }
bool has(gpu::buffer_usage usage, gpu::buffer_usage flag) { return (usage | flag) == usage; }
}
struct geometry::data {
  std::uint32_t vertices{};
  caors::vector<vertex_stream> streams;
  caors::vector<vertex_attribute> attributes;
  std::optional<index_stream> indices;
  joint_palette animation;
  bool tangents{};
  // 用控制块标识原始顶点顺序。属性视图不延长已剔除缓冲区的寿命。
  std::weak_ptr<const data> origin;
  void collect_streams(const geometry& source) {
    // 独立属性流可能被整个裁掉。按源流编号递增遍历，重编号只会向前移动。
    for (std::size_t i = 0; i < source.streams().size(); ++i) {
      auto slot = static_cast<std::uint32_t>(streams.size());
      for (auto& field : attributes) {
        if (field.stream != i)
          continue;
        if (streams.size() == slot)
          streams.push_back(source.streams()[i]);
        field.stream = slot;
      }
    }
  }
};
geometry detail::animation_access::attach(const geometry& source, std::uint32_t frames,
                                          joint_palette binding, bool tangents) {
  auto data = std::make_shared<geometry::data>(*source.data_);
  if (source.required_joints()) {
    // 只有经过蒙皮上传校验的流才能按关节语义剔除，视图允许重排属性。
    auto removed = std::ranges::remove_if(
        data->attributes, [](const auto& a) { return a.location == 5 || a.location == 6; });
    data->attributes.erase(removed.begin(), removed.end());
    data->streams.clear();
    data->collect_streams(source);
  }
  data->animation = std::move(binding);
  data->tangents = tangents;
  geometry result;
  result.data_ = std::move(data);
  result.frames_ = frames;
  return result;
}
const joint_palette& detail::animation_access::binding(const geometry& source) noexcept {
  return source.data_->animation;
}
bool detail::animation_access::tangents(const geometry& source) noexcept {
  return source.data_->tangents;
}
struct mesh::data {
  caors::vector<primitive> parts;
  std::uint32_t slots{};
};
bool detail::animation_access::compatible(const mesh& source) noexcept {
  auto parts = source.primitives();
  if (parts.empty())
    return false;
  const auto& origin = parts.front().source.data_->origin;
  for (const auto& part : parts) {
    const auto& other = part.source.data_->origin;
    if (part.source.animation_frames() || origin.owner_before(other) ||
        other.owner_before(origin) ||
        (part.source.required_joints() && part.source.attributes().size() <= 2))
      return false;
  }
  return true;
}
mesh detail::animation_access::attach(const mesh& source, const geometry& animated) {
  // 复用已验证的范围和槽位。上传尚未提交，绑定此时还不能用于设备校验。
  auto state = std::make_shared<mesh::data>();
  auto parts = source.primitives();
  state->slots = source.material_slots();
  state->parts.reserve(parts.size());
  for (const auto& part : parts) {
    auto& result = state->parts.emplace_back(part);
    if (part.source == parts.front().source) {
      result.source = animated;
      continue;
    }
    auto prefix = parts.first(state->parts.size() - 1);
    auto previous = std::ranges::find(prefix, part.source, &primitive::source);
    if (previous != prefix.end()) {
      result.source = state->parts[static_cast<std::size_t>(previous - prefix.begin())].source;
      continue;
    }
    result.source =
        attach(part.source, animated.animation_frames(), binding(animated), tangents(animated));
  }
  mesh result;
  result.data_ = std::move(state);
  return result;
}
caors::result<geometry_buffer> geometry_buffer::adopt(const gpu::device& device,
                                                      gpu::buffer&& owner) {
  auto desc = device.describe(owner.ref());
  if (desc.failed() || (!has(desc.value().usage, gpu::buffer_usage::vertex) &&
                        !has(desc.value().usage, gpu::buffer_usage::index)))
    return invalid();
  geometry_buffer out;
  out.owner_ = std::make_shared<gpu::buffer>(std::move(owner));
  return out;
}
caors::result<geometry> geometry::create(const gpu::device& device, std::uint32_t vertices,
                                         std::span<const vertex_stream> streams,
                                         std::span<const vertex_attribute> attrs,
                                         std::optional<index_stream> indices) {
  if (!vertices || streams.empty() || attrs.empty())
    return invalid();
  caors::vector<std::uint32_t> ends(streams.size());
  for (std::size_t i = 0; i < attrs.size(); ++i) {
    auto& a = attrs[i];
    auto bytes = gpu::vertex_format_size(a.format);
    if (!bytes || a.stream >= streams.size() || a.offset % 4 ||
        std::ranges::any_of(attrs.first(i),
                            [&](auto& prev) { return prev.location == a.location; }))
      return invalid();
    auto stride = streams[a.stream].stride;
    if (a.offset > stride || bytes > stride - a.offset)
      return invalid();
    ends[a.stream] = std::max(ends[a.stream], a.offset + bytes);
  }
  for (std::size_t i = 0; i < streams.size(); ++i) {
    auto& s = streams[i];
    auto desc = device.describe(s.buffer.ref());
    if (desc.failed() || !has(desc.value().usage, gpu::buffer_usage::vertex) || s.offset % 4 ||
        !s.stride || s.stride % 4 || !ends[i] || s.offset > desc.value().size)
      return invalid();
    // 最后一个顶点只需覆盖实际属性，不要求额外的尾部填充。
    auto available = desc.value().size - s.offset;
    if (available < ends[i] || vertices - 1 > (available - ends[i]) / s.stride)
      return invalid();
  }
  if (indices) {
    auto& s = *indices;
    auto desc = device.describe(s.buffer.ref());
    auto bytes = gpu::index_format_size(s.format);
    if (!bytes || !s.count || s.offset % bytes || desc.failed() ||
        !has(desc.value().usage, gpu::buffer_usage::index) || s.offset > desc.value().size ||
        s.count > (desc.value().size - s.offset) / bytes)
      return invalid();
  }
  auto state = std::make_shared<data>();
  state->origin = state;
  state->vertices = vertices;
  state->streams.assign(streams.begin(), streams.end());
  state->attributes.assign(attrs.begin(), attrs.end());
  state->indices = std::move(indices);
  geometry out;
  out.data_ = std::move(state);
  return out;
}
caors::result<geometry>
geometry::select_attributes(const gpu::device& device,
                            std::span<const vertex_attribute> selected) const {
  if (selected.empty() || selected.size() > attributes().size() || !valid_for(device))
    return invalid();
  if (std::ranges::equal(selected, attributes()))
    return *this;
  if (joints_ && (std::ranges::find(selected, 5u, &vertex_attribute::location) == selected.end() ||
                  std::ranges::find(selected, 6u, &vertex_attribute::location) == selected.end()))
    return invalid();
  try {
    auto state = std::make_shared<data>();
    state->origin = data_->origin;
    state->vertices = vertex_count();
    state->indices = data_->indices;
    state->animation = data_->animation;
    state->tangents = data_->tangents;
    for (auto& field : selected) {
      if (std::ranges::find(attributes(), field) == attributes().end() ||
          std::ranges::find(state->attributes, field) != state->attributes.end())
        return invalid();
      state->attributes.push_back(field);
    }
    state->collect_streams(*this);
    geometry out;
    out.data_ = std::move(state);
    out.joints_ = joints_;
    out.frames_ = frames_;
    return out;
  } catch (const std::bad_alloc&) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
}
std::uint32_t geometry::vertex_count() const noexcept { return data_ ? data_->vertices : 0; }
std::span<const vertex_stream> geometry::streams() const noexcept {
  return data_ ? std::span(data_->streams) : std::span<const vertex_stream>{};
}
std::span<const vertex_attribute> geometry::attributes() const noexcept {
  return data_ ? std::span(data_->attributes) : std::span<const vertex_attribute>{};
}
const index_stream* geometry::indices() const noexcept {
  return data_ && data_->indices ? &*data_->indices : nullptr;
}
bool geometry::valid_for(const gpu::device& d) const noexcept {
  if (!data_ || (frames_ && !d.contains(data_->animation.group())) ||
      (indices() && !d.contains(indices()->buffer.ref())))
    return false;
  return std::ranges::all_of(streams(), [&](auto& s) { return d.contains(s.buffer.ref()); });
}
caors::result<mesh> mesh::create(const gpu::device& device, const geometry& source) {
  const auto* indices = source.indices();
  const primitive part{source, 0, indices ? indices->count : source.vertex_count(), 0};
  return create(device, {&part, 1}, 1);
}
caors::result<mesh> mesh::create(const gpu::device& device, std::span<const primitive> parts,
                                 std::uint32_t slots) {
  if (parts.empty() || !slots)
    return invalid();
  for (auto& p : parts) {
    auto* indices = p.source.indices();
    auto available = indices ? indices->count : p.source.vertex_count();
    if (!p.source.valid_for(device) || p.material_slot >= slots || !p.count ||
        p.first > available || p.count > available - p.first)
      return invalid();
  }
  auto state = std::make_shared<data>();
  state->slots = slots;
  state->parts.assign(parts.begin(), parts.end());
  mesh out;
  out.data_ = std::move(state);
  return out;
}
std::span<const primitive> mesh::primitives() const noexcept {
  return data_ ? std::span(data_->parts) : std::span<const primitive>{};
}
std::uint32_t mesh::material_slots() const noexcept { return data_ ? data_->slots : 0; }
} // namespace granit::rendering
