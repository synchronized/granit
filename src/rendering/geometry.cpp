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
};
geometry detail::animation_access::attach(const geometry& source, std::uint32_t frames,
                                          joint_palette binding, bool tangents) {
  auto data = std::make_shared<geometry::data>(*source.data_);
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
    // 独立属性流可能被整个裁掉。按源流编号递增遍历，重编号只会向前移动。
    for (std::size_t i = 0; i < streams().size(); ++i) {
      auto slot = static_cast<std::uint32_t>(state->streams.size());
      for (auto& field : state->attributes) {
        if (field.stream != i)
          continue;
        if (state->streams.size() == slot)
          state->streams.push_back(streams()[i]);
        field.stream = slot;
      }
    }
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
