// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/skin.h>

namespace granit::rendering {
/** 一条逐顶点流。数据从首顶点起算，步长以字节计。 */
struct vertex_data {
  std::span<const std::byte> bytes;
  std::uint32_t stride;
};
/** 紧密排列的原生索引，无需调用方补齐传输尾部。 */
struct index_data {
  std::span<const std::byte> bytes;
  index_format format;
};
/** 每顶点四个影响。权重非负、有限且总和为一，零权重也需合法索引。 */
struct skin_vertex {
  std::array<std::uint32_t, 4> joints;
  std::array<float, 4> weights;
};
struct geometry_upload_desc {
  std::uint32_t vertex_count;
  std::span<const vertex_data> streams;
  std::span<const vertex_attribute> attributes;
  std::optional<index_data> indices{};
  /** 可选，逐顶点追加位置 5、6 的索引与权重。 */
  std::span<const skin_vertex> skin{};
};

/** 设备线程独占。移动转移请求，销毁放弃交付，不撤回已接纳的工作。 */
class geometry_upload_request {
  std::optional<caors::result<geometry, caors::error>> advance_async();
  std::optional<caors::result<gpu::queued<geometry>>> advance(const gpu::device&,
                                                              bool wait_for_upload);
  std::optional<caors::result<gpu::queued<geometry>>> advance_queued_async();
  friend struct gpu::detail::compound_async;
  void watch(gpu::detail::notification&, bool) noexcept;
  struct state;
  std::unique_ptr<state> data_;
  explicit geometry_upload_request(std::unique_ptr<state>);
  gpu::buffer_request* pending() noexcept;
  const gpu::submission* submitted() const noexcept;
  caors::result<void> record(const gpu::device&, gpu::buffer);

public:
  geometry_upload_request(geometry_upload_request&&) noexcept;
  geometry_upload_request& operator=(geometry_upload_request&&) noexcept;
  ~geometry_upload_request();
  /** 验证并复制流、属性及索引，发起共享缓冲区请求。调用返回后即可释放输入。 */
  [[nodiscard]] static caors::result<geometry_upload_request> begin(const gpu::device&,
                                                                    geometry_upload_desc);
  /** 在原设备上推进录制和提交，外层空表示仍需宿主推进。终态只能取一次。
   * 传错设备不消费请求，原设备关闭后应放弃请求。 */
  [[nodiscard]] std::optional<caors::result<geometry>> try_take(const gpu::device&);
  /** 默认队列接纳最终上传后交付，与 try_take 共享一次消费权。见 gpu::queued。 */
  [[nodiscard]] std::optional<caors::result<gpu::queued<geometry>>>
  try_take_queued(const gpu::device&);
  /** 幂等，放弃未取结果。 */
  void cancel() noexcept;
};

/** 模型空间绝对顶点。整个片段均可省略切线，显式切线 w 为固定手性 ±1。 */
struct animated_vertex {
  std::array<float, 3> position{}, normal{};
  std::array<float, 4> tangent{};
};

class mesh_animation_request;

/** 设备线程独占。结果几何共享原缓冲，独立拥有不可变动画版本。
 * 移动转移请求，销毁放弃交付，不撤回已接纳的工作。 */
class vertex_animation_request {
  friend class mesh_animation_request;
  friend struct gpu::detail::compound_async;
  palette_batch_request batch_;
  geometry result_;
  vertex_animation_request(palette_batch_request batch, geometry result)
      : batch_(std::move(batch)), result_(std::move(result)) {}
  std::optional<caors::result<geometry>> advance_async();
  std::optional<caors::result<gpu::queued<geometry>>> advance_queued_async();
  void watch(gpu::detail::notification&, bool) noexcept;

public:
  /** 立即复制按帧排列的完整顶点表，顶点顺序须与源几何一致，帧数非零。
   * 蒙皮源自动去除关节索引与权重。拒绝无效方向、跨设备或已有顶点动画，
   * 超出单个存储绑定上限时返回不支持。 */
  [[nodiscard]] static caors::result<vertex_animation_request>
  begin(const gpu::device&, const geometry&, std::uint32_t frames,
        std::span<const animated_vertex> vertices);
  /** 同一源几何及其属性视图共享一张表，保留图元顺序、范围和材质槽。 */
  [[nodiscard]] static caors::result<mesh_animation_request>
  begin(const gpu::device&, const mesh&, std::uint32_t frames,
        std::span<const animated_vertex> vertices);
  /** 等待上传成功。两个入口共用一次交付，空表示待推进，错误设备不消费。 */
  [[nodiscard]] std::optional<caors::result<geometry>> try_take(const gpu::device&);
  /** 提交接纳后提前交付，仅限同一默认队列，退休时检查连续成功。 */
  [[nodiscard]] std::optional<caors::result<gpu::queued<geometry>>>
  try_take_queued(const gpu::device&);
};

/** 设备线程独占的网格上传。销毁放弃交付，不撤回已接纳的工作。 */
class mesh_animation_request {
  friend class vertex_animation_request;
  friend struct gpu::detail::compound_async;
  vertex_animation_request upload_;
  mesh result_;
  mesh_animation_request(vertex_animation_request upload, mesh result)
      : upload_(std::move(upload)), result_(std::move(result)) {}
  std::optional<caors::result<mesh>> advance_async();
  std::optional<caors::result<gpu::queued<mesh>>> advance_queued_async();
  void watch(gpu::detail::notification& node, bool attach) noexcept { upload_.watch(node, attach); }

public:
  /** 等待上传成功。两个入口共用一次交付，空表示待推进，错误设备不消费。 */
  [[nodiscard]] std::optional<caors::result<mesh>> try_take(const gpu::device&);
  /** 提交接纳后提前交付，仅限同一默认队列，退休时检查连续成功。 */
  [[nodiscard]] std::optional<caors::result<gpu::queued<mesh>>> try_take_queued(const gpu::device&);
};
} // namespace granit::rendering
