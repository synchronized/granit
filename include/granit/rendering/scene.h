// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/slot_map.h>
#include <caors/math/geometry.h>
#include <caors/math/matrix.h>
#include <granit/rendering/geometry.h>
#include <granit/rendering/material.h>

namespace granit::rendering {
/** 仅在本次运行的所属场景基线中有效，不能用作快照下标。 */
class object_id {
  friend class scene;
  caors::slot_map<std::size_t>::handle value_;

public:
  friend bool operator==(object_id, object_id) noexcept = default;
};
struct sync_point {
  std::uint64_t epoch{}, sequence{};
  friend bool operator==(sync_point, sync_point) noexcept = default;
};
/** 世界距离下限。未驻留时只保留需求。 */
struct lod_level {
  float distance{};
  std::optional<mesh> resident;
};
/** 世界空间包围体由提取方提供，副本共享固定版本的几何与材质。 */
struct object {
  caors::math::mat4_t<float> world{1.0f};
  std::variant<caors::math::sphere, caors::math::aabb> bounds{};
  std::vector<lod_level> levels;
  std::vector<material> materials;
};
enum class operation { create, update, remove };
struct change {
  operation op{};
  object_id id{};
  object value{};
};
enum class scene_issue {
  invalid_epoch,
  invalid_sequence,
  invalid_id,
  invalid_object,
  invalid_view,
  capacity,
  exhausted,
  allocation_failed
};
template <class T> using scene_result = caors::result<T, scene_issue>;
struct snapshot_stats {
  std::size_t capacity{}, live{}, peak{}, bytes{}, peak_bytes{};
};
struct snapshot_object {
  object_id id;
  object value;
};
/** 只读版本，副本共享底层存储，可跨视图持有。 */
class snapshot {
  friend class scene;
  struct data;
  std::shared_ptr<const data> data_;
  explicit snapshot(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  [[nodiscard]] sync_point applied() const noexcept;
  [[nodiscard]] std::uint64_t revision() const noexcept;
  /** 借用至该版本最后一个持有者释放。 */
  [[nodiscard]] std::span<const snapshot_object> objects() const noexcept;
  [[nodiscard]] std::size_t holders() const noexcept;
};
/** 单线程控制域，增量应用和快照发布独立推进。 */
class scene {
  struct state;
  std::unique_ptr<state> data_;

public:
  explicit scene(std::size_t snapshot_capacity);
  scene(scene&&) noexcept;
  scene& operator=(scene&&) noexcept;
  ~scene();
  /** 安装更高 Epoch 的完整基线。成功才废弃旧身份。 */
  [[nodiscard]] scene_result<std::vector<object_id>> replace(sync_point, std::span<const object>);
  /** 原子应用下一批，按创建顺序返回新身份。验证失败时允许修正后重试。 */
  [[nodiscard]] scene_result<std::vector<object_id>> apply(sync_point, std::span<const change>);
  /** 返回完整版本。槽满时保留已应用进度，释放旧读者后可重试。 */
  [[nodiscard]] scene_result<snapshot> publish();
  [[nodiscard]] sync_point applied() const noexcept;
  [[nodiscard]] std::uint64_t published_revision() const noexcept;
  [[nodiscard]] snapshot_stats stats() const noexcept;
  /** 校验场景归属及代次，可用于回查拾取结果。 */
  [[nodiscard]] bool contains(object_id) const noexcept;
};
/** 下标只在所属视图的当前快照中有效。 */
struct visible_object {
  std::size_t index, desired;
  std::optional<std::size_t> resident;
};
struct lod_demand {
  object_id id;
  std::size_t desired;
};
/** 单视图持有当前快照。每个视图独立推进，失败保留先前结果。 */
class view {
  std::optional<snapshot> source_;
  std::vector<visible_object> visible_;
  std::vector<lod_demand> demands_;

public:
  /** 六个面向内的世界空间裁剪平面，自动归一化。 */
  [[nodiscard]] scene_result<void> consume(snapshot, caors::math::frustum,
                                           caors::math::vec3_t<float> eye);
  /** 返回结果借用至下一次成功消费或释放视图。 */
  [[nodiscard]] const snapshot* source() const noexcept { return source_ ? &*source_ : nullptr; }
  [[nodiscard]] std::span<const visible_object> visible() const noexcept { return visible_; }
  [[nodiscard]] std::span<const lod_demand> demands() const noexcept { return demands_; }
};
} // namespace granit::rendering
