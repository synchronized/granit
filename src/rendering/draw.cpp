// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "draw_list_access.h"
#include <algorithm>
#include <caors/containers/vector.h>
#include <cstring>
#include <granit/rendering/draw.h>
#include <numeric>

namespace granit::rendering {
scene_result<draw_list> draw_list::collect(const gpu::device& device, const visibility& objects) {
  auto* source = objects.source();
  if (!source)
    return caors::unexpected{scene_issue::invalid_view};
  draw_list result;
  for (auto& hit : objects.visible()) {
    if (!hit.resident)
      continue;
    auto& row = source->objects()[hit.index];
    auto& model = *row.value.levels[*hit.resident].resident;
    for (auto& part : model.primitives()) {
      auto pose = part.source.required_joints() ? row.value.pose : joint_palette{};
      if (pose.size() && !device.contains(pose.group()))
        return caors::unexpected{scene_issue::invalid_object};
      auto& binding = row.value.materials[part.material_slot];
      if (!part.source.valid_for(device) || !device.contains(binding.group()))
        return caors::unexpected{scene_issue::invalid_object};
      if (binding.discarded())
        continue;
      auto& bounds = row.value.bounds;
      auto* s = std::get_if<caors::math::sphere>(&bounds);
      auto center = s ? s->center
                      : std::get<caors::math::aabb>(bounds).min * 0.5f +
                            std::get<caors::math::aabb>(bounds).max * 0.5f;
      result.packets_.push_back({row.id, row.value.world, part, binding, center, pose});
    }
  }
  return result;
}
scene_result<void> draw_list::sort(std::span<const std::optional<std::uint64_t>> keys) {
  if (keys.size() != packets_.size())
    return caors::unexpected{scene_issue::invalid_object};
  caors::vector<std::size_t> order(keys.size());
  std::iota(order.begin(), order.end(), std::size_t{});
  for (auto it = order.begin(); it != order.end();) {
    if (!keys[*it]) {
      ++it;
      continue;
    }
    auto end = std::find_if(it, order.end(), [&](auto i) { return !keys[i]; });
    std::stable_sort(it, end, [&](auto a, auto b) { return *keys[a] < *keys[b]; });
    it = end;
  }
  caors::vector<draw_packet> next;
  next.reserve(order.size());
  for (auto i : order)
    next.push_back(std::move(packets_[i]));
  packets_.swap(next);
  return {};
}
scene_result<caors::vector<draw_batch>> draw_list::batches(std::uint32_t max_instances) const {
  if (!max_instances)
    return caors::unexpected{scene_issue::capacity};
  caors::vector<draw_batch> result;
  for (std::size_t i = 0; i < packets_.size(); ++i) {
    if (!result.empty() && result.back().count < max_instances) {
      auto& a = packets_[result.back().first];
      auto& b = packets_[i];
      if (a.pose.group() == b.pose.group() && a.binding.group() == b.binding.group() &&
          a.part.source == b.part.source && a.part.first == b.part.first &&
          a.part.count == b.part.count &&
          detail::surface_raster(a.binding.sidedness(), a.world) ==
              detail::surface_raster(b.binding.sidedness(), b.world)) {
        ++result.back().count;
        continue;
      }
    }
    result.push_back({i, 1});
  }
  return result;
}
namespace {
bool valid(instance_layout layout) {
  return (layout.order == matrix_order::columns || layout.order == matrix_order::rows) &&
         layout.stride % 16 == 0 && layout.matrix_offset % 16 == 0 &&
         layout.matrix_offset <= layout.stride && layout.stride - layout.matrix_offset >= 64;
}
scene_result<caors::shared_byte_buffer> pack(std::span<const draw_packet> packets,
                                             instance_layout layout) {
  if (!valid(layout))
    return caors::unexpected{scene_issue::invalid_object};
  if (packets.size() > layout.budget / layout.stride)
    return caors::unexpected{scene_issue::capacity};
  caors::byte_buffer bytes;
  auto size = packets.size() * layout.stride;
  if (!bytes.try_reserve(size))
    return caors::unexpected{scene_issue::allocation_failed};
  bytes.resize(size);
  for (std::size_t i = 0; i < packets.size(); ++i) {
    auto* dst = bytes.data() + i * layout.stride + layout.matrix_offset;
    const auto& world = packets[i].world;
    for (int col = 0; col < 4; ++col) {
      if (layout.order == matrix_order::columns)
        std::memcpy(dst + 16 * col, &world[col][0], 16);
      else
        for (int row = 0; row < 4; ++row)
          std::memcpy(dst + 16 * row + 4 * col, &world[col][row], 4);
    }
  }
  auto packed = std::move(bytes).freeze();
  if (packed.failed())
    return caors::unexpected{scene_issue::allocation_failed};
  return std::move(packed).value();
}
} // namespace
scene_result<caors::vector<draw_batch>> draw_list::batches(instance_layout layout) const {
  if (!valid(layout))
    return caors::unexpected{scene_issue::invalid_object};
  return batches(
      static_cast<std::uint32_t>(std::min<std::size_t>(UINT32_MAX, layout.budget / layout.stride)));
}
scene_result<caors::shared_byte_buffer> draw_list::pack_instances(instance_layout layout,
                                                                  draw_batch batch) const {
  if (!batch.count || batch.first > packets_.size() || batch.count > packets_.size() - batch.first)
    return caors::unexpected{scene_issue::invalid_object};
  return pack(packets().subspan(batch.first, batch.count), layout);
}
scene_result<caors::shared_byte_buffer> draw_list::pack_instances(instance_layout layout) const {
  return pack(packets(), layout);
}
} // namespace granit::rendering
