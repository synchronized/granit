// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/device.h>
#include <memory>

namespace granit::rendering {
namespace detail {
struct animation_access;
}
/** 设备线程移交唯一缓冲区所有者。副本共享其寿命，失败保留输入。 */
class geometry_buffer {
  std::shared_ptr<const gpu::buffer> owner_;

public:
  geometry_buffer() = default;
  [[nodiscard]] static caors::result<geometry_buffer> adopt(const gpu::device&, gpu::buffer&&);
  /** 借用随最后一个所有者或设备失效。 */
  [[nodiscard]] gpu::buffer_ref ref() const noexcept {
    return owner_ ? owner_->ref() : gpu::buffer_ref{};
  }
};
using vertex_format = gpu::vertex_format;
using index_format = gpu::index_format;
/** 顶点流的字节起点和非零步长，均为四的倍数。 */
struct vertex_stream {
  geometry_buffer buffer;
  std::uint64_t offset{};
  std::uint32_t stride{};
};
/** 同一几何内位置唯一，偏移相对单个顶点。 */
using vertex_attribute = gpu::vertex_attribute;
/** 索引起点按元素宽度对齐，数量以元素计。 */
struct index_stream {
  geometry_buffer buffer;
  std::uint64_t offset{};
  std::uint32_t count{};
  index_format format{};
};
/** 共享的不可变几何描述。视图借用至最后一份副本释放。 */
class geometry {
  struct data;
  std::shared_ptr<const data> data_;

public:
  geometry() = default;
  /** 返回经上传校验的关节数量下限，零表示无需关节。 */
  [[nodiscard]] std::uint32_t required_joints() const noexcept { return joints_; }

private:
  friend class geometry_upload_request;
  friend struct detail::animation_access;
  std::uint32_t frames_{};
  std::uint32_t joints_{};

public:
  /** 仅同一份不可变几何的副本相等。 */
  friend bool operator==(const geometry&, const geometry&) noexcept = default;
  /** 预烘焙顶点帧数。零表示不使用顶点动画。 */
  [[nodiscard]] std::uint32_t animation_frames() const noexcept { return frames_; }
  /** 设备线程检查归属、用途、布局和容量，复制输入。索引值由上传方保证。 */
  [[nodiscard]] static caors::result<geometry> create(const gpu::device&, std::uint32_t vertices,
                                                      std::span<const vertex_stream>,
                                                      std::span<const vertex_attribute>,
                                                      std::optional<index_stream> indices = {});
  /** 设备线程从原属性中选择非空子集。保留索引、动画和蒙皮，按原顺序压紧仍使用的流。
   * 属性须与原描述完全一致且不重复，蒙皮必须保留位置 5、6。结果共享缓冲所有权。
   */
  [[nodiscard]] caors::result<geometry> select_attributes(const gpu::device&,
                                                          std::span<const vertex_attribute>) const;
  [[nodiscard]] std::uint32_t vertex_count() const noexcept;
  [[nodiscard]] std::span<const vertex_stream> streams() const noexcept;
  [[nodiscard]] std::span<const vertex_attribute> attributes() const noexcept;
  [[nodiscard]] const index_stream* indices() const noexcept;
  /** 在设备线程复核实际归属，关闭后失败。 */
  [[nodiscard]] bool valid_for(const gpu::device&) const noexcept;
};
/** 首元素和数量按索引计，无索引时按顶点计。 */
struct primitive {
  geometry source;
  std::uint32_t first{}, count{}, material_slot{};
};
/** 多个绘制范围和材质槽，副本共享几何和绑定描述。 */
class mesh {
  friend struct detail::animation_access;
  struct data;
  std::shared_ptr<const data> data_;

public:
  mesh() = default;
  /** 设备线程用完整索引或顶点范围创建单图元网格，使用材质槽 0。 */
  [[nodiscard]] static caors::result<mesh> create(const gpu::device&, const geometry&);
  /** 设备线程验证每个绘制范围和材质槽编号，成功后拥有描述副本。 */
  [[nodiscard]] static caors::result<mesh> create(const gpu::device&, std::span<const primitive>,
                                                  std::uint32_t material_slots);
  /** 借用至最后一份网格副本释放。 */
  [[nodiscard]] std::span<const primitive> primitives() const noexcept;
  [[nodiscard]] std::uint32_t material_slots() const noexcept;
};
} // namespace granit::rendering
