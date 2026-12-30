// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/math/matrix.h>
#include <granit/rendering/geometry.h>

namespace granit::rendering {

/** 不可变设备版本。副本共享绑定及其资源，空版本用于静态对象。 */
class joint_palette {
  friend class palette_request;
  struct data;
  std::shared_ptr<const data> data_;

public:
  friend bool operator==(const joint_palette&, const joint_palette&) noexcept = default;
  [[nodiscard]] std::uint32_t size() const noexcept;
  /** 借用至最后一个版本副本释放或设备关闭。 */
  [[nodiscard]] gpu::bind_group_ref group() const noexcept;
  [[nodiscard]] gpu::bind_group_layout_ref layout() const noexcept;
};
/** 设备线程独占，销毁放弃结果。 */
class palette_request {
  friend struct gpu::detail::compound_async;
  std::optional<caors::result<joint_palette>> advance_async();
  void watch(gpu::detail::notification&, bool) noexcept;
  struct state;
  std::unique_ptr<state> data_;
  explicit palette_request(std::unique_ptr<state>);

public:
  palette_request(palette_request&&) noexcept;
  palette_request& operator=(palette_request&&) noexcept;
  ~palette_request();
  /** 立即复制 1 至 256 个有限仿射矩阵，输入为对象局部空间的最终蒙皮变换。 */
  [[nodiscard]] static caors::result<palette_request>
  begin(const gpu::device&, std::span<const caors::math::mat4_t<float>>);
  /** 在原设备推进，空表示等待，终态取一次。错误设备不消费请求。 */
  [[nodiscard]] std::optional<caors::result<joint_palette>> try_take(const gpu::device&);
};
} // namespace granit::rendering
