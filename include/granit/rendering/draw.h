// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <granit/rendering/scene.h>

namespace granit::rendering {
namespace detail {
struct draw_list_access;
}
/** 拥有绘制依赖。世界矩阵与对象身份来自同一快照。 */
struct draw_packet {
  object_id id;
  caors::math::mat4_t<float> world;
  primitive part;
  material binding;
  caors::vec3 center{};
  joint_palette pose{};
  std::optional<vertex_sample> animation{};
};
struct draw_batch {
  std::size_t first;
  std::uint32_t count;
};
/** 仅指定对象表中的矩阵存储顺序，不改变场景的变换约定。 */
enum class matrix_order { columns, rows };
struct instance_layout {
  std::size_t stride{64}, matrix_offset{}, budget{SIZE_MAX};
  matrix_order order{matrix_order::columns};
};
/** 单次绘制的 CPU 中间数据，不依赖原场景或视图的寿命。 */
class draw_list {
  friend struct detail::draw_list_access;
  caors::vector<draw_packet> packets_;

public:
  /** 设备线程核验归属，无驻留级的对象仅在视图中保留需求。 */
  [[nodiscard]] static scene_result<draw_list> collect(const gpu::device&, const visibility&);
  /** 借用至重排或列表释放。 */
  [[nodiscard]] std::span<const draw_packet> packets() const noexcept { return packets_; }
  /** 每个包一个键。空键保持原位并分隔可稳定排序的区间。 */
  [[nodiscard]] scene_result<void> sort(std::span<const std::optional<std::uint64_t>> keys);
  /** 同绘制条件下按连续兼容范围分批。共享绑定的不同姿态可合批，
   * 自定义实例流须逐包处理 pose 的两个关节起点和插值权重。排序后需重新取得批次。 */
  [[nodiscard]] scene_result<caors::vector<draw_batch>> batches(std::uint32_t max_instances) const;
  /** 按单次绑定的字节预算分批，尾部不足一条记录的空间不计入容量。 */
  [[nodiscard]] scene_result<caors::vector<draw_batch>> batches(instance_layout layout) const;
  /** 仅打包指定范围，首条矩阵从批内零号记录开始。排序后须重新取得批次。 */
  [[nodiscard]] scene_result<caors::shared_byte_buffer> pack_instances(instance_layout,
                                                                       draw_batch) const;
  /** 按当前顺序打包矩阵，默认列主序，容量按字节计。 */
  [[nodiscard]] scene_result<caors::shared_byte_buffer> pack_instances(instance_layout) const;
};
} // namespace granit::rendering
