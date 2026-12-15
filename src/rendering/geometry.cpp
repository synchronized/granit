// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <granit/rendering/geometry.h>
#include <vector>

namespace granit::rendering {
namespace {
auto invalid() { return caors::unexpected{caors::error{caors::errc::invalid_argument}}; }
bool has(gpu::buffer_usage usage, gpu::buffer_usage flag) { return (usage | flag) == usage; }
std::uint32_t width(vertex_format f) {
  switch (f) {
  case vertex_format::unorm8x4:
  case vertex_format::float1:
    return 4;
  case vertex_format::float2:
    return 8;
  case vertex_format::float3:
    return 12;
  case vertex_format::float4:
    return 16;
  }
  return 0;
}
}
struct geometry::data {
  std::uint32_t vertices{};
  std::vector<vertex_stream> streams;
  std::vector<vertex_attribute> attributes;
  std::optional<index_stream> indices;
};
struct mesh::data {
  std::vector<primitive> parts;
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
  std::vector<std::uint32_t> ends(streams.size());
  for (std::size_t i = 0; i < attrs.size(); ++i) {
    auto& a = attrs[i];
    auto bytes = width(a.format);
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
    auto bytes = s.format == index_format::uint16 ? 2u : s.format == index_format::uint32 ? 4u : 0u;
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
  if (!data_ || (indices() && !d.contains(indices()->buffer.ref())))
    return false;
  return std::ranges::all_of(streams(), [&](auto& s) { return d.contains(s.buffer.ref()); });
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
