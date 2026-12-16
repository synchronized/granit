// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/scene.h>

namespace granit::rendering {
/** 拥有绘制依赖。世界矩阵与对象身份来自同一快照。 */
struct draw_packet {
  object_id id;
  caors::math::mat4_t<float> world;
  primitive part;
  material binding;
  caors::math::vec3_t<float> center{};
};
struct draw_batch {
  std::size_t first;
  std::uint32_t count;
};
struct instance_layout {
  std::size_t stride{64}, matrix_offset{}, budget{SIZE_MAX};
};
/** 单次绘制的 CPU 中间数据，不依赖原场景或视图的寿命。 */
class draw_list {
  friend class opaque_request;
  friend class shadow_cache;
  std::vector<draw_packet> packets_;

public:
  /** 设备线程核验归属，无驻留级的对象仅在视图中保留需求。 */
  [[nodiscard]] static scene_result<draw_list> collect(const gpu::device&, const view&);
  /** 借用至重排或列表释放。 */
  [[nodiscard]] std::span<const draw_packet> packets() const noexcept { return packets_; }
  /** 每个包一个键。空键保持原位并分隔可稳定排序的区间。 */
  [[nodiscard]] scene_result<void> sort(std::span<const std::optional<std::uint64_t>> keys);
  /** 同绘制条件下按连续兼容范围分批。排序后需重新取得批次。 */
  [[nodiscard]] scene_result<std::vector<draw_batch>> batches(std::uint32_t max_instances) const;
  /** 按当前顺序打包列主序矩阵，容量按字节计。 */
  [[nodiscard]] scene_result<caors::shared_byte_buffer> pack_instances(instance_layout) const;
};
} // namespace granit::rendering
