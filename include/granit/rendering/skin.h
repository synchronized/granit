// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <caors/math/matrix.h>
#include <granit/rendering/geometry.h>

namespace granit::rendering {

/** 不可变设备版本。副本共享绑定及其资源，空版本用于静态对象。 */
class joint_palette {
  friend class vertex_animation_request;
  friend class palette_batch_request;
  struct data;
  std::shared_ptr<const data> data_;
  std::uint32_t target_{};
  float weight_{};

public:
  friend bool operator==(const joint_palette&, const joint_palette&) noexcept = default;
  [[nodiscard]] std::uint32_t size() const noexcept;
  /** 本版本在共享绑定内的矩阵起始下标，空版本返回零。 */
  [[nodiscard]] std::uint32_t first_joint() const noexcept;
  /** 生成同批等长原始姿态的逐关节仿射插值，副本共享存储，无分配或上传。
   * 权重必须有限且在 [0,1]，端点返回对应原始版本。拒绝空版本和嵌套插值。
   * 不保证旋转刚性。可跨线程读取，绘制时仍须验证设备归属。 */
  [[nodiscard]] caors::result<joint_palette> interpolate(const joint_palette& target,
                                                         float weight) const noexcept;
  /** 目标姿态的矩阵起点。单姿态返回自身起点，插值权重为零。 */
  [[nodiscard]] std::uint32_t target_joint() const noexcept;
  [[nodiscard]] float weight() const noexcept { return weight_; }
  /** 批内共享绑定。借用至最后一个版本副本释放或设备关闭。 */
  [[nodiscard]] gpu::bind_group_ref group() const noexcept;
  [[nodiscard]] gpu::bind_group_layout_ref layout() const noexcept;
};
/** 单个对象的最终蒙皮矩阵，仅在发起请求时借用。 */
using palette_matrices = std::span<const caors::math::mat4_t<float>>;

/** 设备线程独占的姿态缓存。最多保留三页，版本和命令均释放后可复用同容量页。
 * 缓存可先于请求和姿态销毁。每次更新仍创建独立姿态版本。
 */
class palette_cache {
  friend class palette_batch_request;
  struct data;
  std::shared_ptr<data> data_;
};

/** 同一设备上的不可变姿态批次。独占请求，销毁不撤回已接纳的提交。 */
class palette_batch_request {
  friend class vertex_animation_request;
  friend class palette_request;
  friend struct gpu::detail::compound_async;
  std::optional<caors::result<caors::vector<joint_palette>>> advance_async();
  std::optional<caors::result<gpu::queued<caors::vector<joint_palette>>>> advance_queued_async();
  void watch(gpu::detail::notification&, bool) noexcept;
  struct state;
  std::unique_ptr<state> data_;
  explicit palette_batch_request(std::unique_ptr<state>);
  std::optional<caors::result<gpu::queued<caors::vector<joint_palette>>>>
  advance(const gpu::device&, bool wait_for_upload);

public:
  palette_batch_request(palette_batch_request&&) noexcept;
  palette_batch_request& operator=(palette_batch_request&&) noexcept;
  ~palette_batch_request();
  /** 设备线程立即复制非空批次。每个姿态含 1 至 256 个有限仿射矩阵。
   * 批内共享布局、缓冲和绑定组。总字节数须符合缓冲及单次存储绑定上限。
   */
  [[nodiscard]] static caors::result<palette_batch_request>
  begin(const gpu::device&, std::span<const palette_matrices>, palette_cache* cache = nullptr);
  /** 在原设备线程推进，按输入顺序一次交付全部版本。空表示等待，错误设备不消费。 */
  [[nodiscard]] std::optional<caors::result<caors::vector<joint_palette>>>
  try_take(const gpu::device&);
  /** 设备线程推进，上传被接纳即可交付，仅供同一默认队列后续提交使用。
   * 空表示仍需推进，错误设备不消费。与 try_take 共享一次交付，接纳不保证完成。
   */
  [[nodiscard]] std::optional<caors::result<gpu::queued<caors::vector<joint_palette>>>>
  try_take_queued(const gpu::device&);
};

/** 设备线程独占，销毁放弃结果。 */
class palette_request {
  friend struct gpu::detail::compound_async;
  std::optional<caors::result<joint_palette>> advance_async();
  std::optional<caors::result<gpu::queued<joint_palette>>> advance_queued_async();
  void watch(gpu::detail::notification&, bool) noexcept;
  palette_batch_request batch_;
  explicit palette_request(palette_batch_request batch) : batch_(std::move(batch)) {}

public:
  palette_request(palette_request&&) noexcept;
  palette_request& operator=(palette_request&&) noexcept;
  ~palette_request();
  /** 立即复制 1 至 256 个有限仿射矩阵，输入为对象局部空间的最终蒙皮变换。 */
  [[nodiscard]] static caors::result<palette_request> begin(const gpu::device&, palette_matrices,
                                                            palette_cache* cache = nullptr);
  /** 在原设备推进，空表示等待，终态取一次。错误设备不消费请求。 */
  [[nodiscard]] std::optional<caors::result<joint_palette>> try_take(const gpu::device&);
  /** 默认队列接纳最终上传后交付，与 try_take 共享一次消费权。见 gpu::queued。 */
  [[nodiscard]] std::optional<caors::result<gpu::queued<joint_palette>>>
  try_take_queued(const gpu::device&);
};
} // namespace granit::rendering
