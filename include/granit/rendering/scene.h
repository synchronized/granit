// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <bit>
#include <caors/containers/slot_map.h>
#include <caors/containers/vector.h>
#include <caors/math/geometry.h>
#include <caors/math/matrix.h>
#include <functional>
#include <granit/rendering/geometry.h>
#include <granit/rendering/material.h>
#include <granit/rendering/skin.h>
#include <string_view>
#include <type_traits>

namespace granit::rendering {
/** 仅在本次运行的所属场景基线中有效，不能用作快照下标。 */
class object_id {
  friend class scene;
  friend class snapshot;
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
/** 使用同一对象各驻留动画级的帧号，权重须有限且在 [0,1]。 */
struct vertex_sample {
  std::uint32_t first{}, target{};
  float weight{};
  friend bool operator==(vertex_sample, vertex_sample) noexcept = default;
};
/** 世界空间包围体由提取方提供，副本共享固定版本的几何与材质。 */
struct object {
  caors::math::mat4_t<float> world{1.0f};
  std::variant<caors::math::sphere, caors::math::aabb> bounds{};
  caors::vector<lod_level> levels;
  caors::vector<material> materials;
  joint_palette pose{};
  std::optional<vertex_sample> animation{};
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
  friend class visibility;
  friend class demand_source;
  friend class scene;
  struct data;
  std::shared_ptr<const data> data_;
  explicit snapshot(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  /** 复制一次性场景，基线为 {1, 0}。身份仅供本快照使用，增量更新请保留 scene。 */
  [[nodiscard]] static scene_result<snapshot> create(std::span<const object>);
  [[nodiscard]] sync_point applied() const noexcept;
  [[nodiscard]] std::uint64_t revision() const noexcept;
  /** 借用至该版本最后一个持有者释放。 */
  [[nodiscard]] std::span<const snapshot_object> objects() const noexcept;
  [[nodiscard]] std::size_t holders() const noexcept;
};
/** 单线程控制域，增量应用和快照发布独立推进。 */
class scene {
  friend class feedback_cursor;
  struct state;
  std::unique_ptr<state> data_;

public:
  explicit scene(std::size_t snapshot_capacity);
  scene(scene&&) noexcept;
  scene& operator=(scene&&) noexcept;
  ~scene();
  /** 安装更高 Epoch 的完整基线。成功才废弃旧身份。 */
  [[nodiscard]] scene_result<caors::vector<object_id>> replace(sync_point, std::span<const object>);
  /** 原子应用下一批，按创建顺序返回新身份。验证失败时允许修正后重试。 */
  [[nodiscard]] scene_result<caors::vector<object_id>> apply(sync_point, std::span<const change>);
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
class visibility {
  std::optional<snapshot> source_;
  caors::vector<visible_object> visible_;
  caors::vector<lod_demand> demands_;

public:
  /** 六个面向内的世界空间裁剪平面，自动归一化。 */
  [[nodiscard]] scene_result<void> consume(snapshot, caors::math::frustum, caors::vec3 eye);
  /** 返回结果借用至下一次成功消费或释放视图。 */
  [[nodiscard]] const snapshot* source() const noexcept {
    return source_ && source_->data_ ? &*source_ : nullptr;
  }
  [[nodiscard]] std::span<const visible_object> visible() const noexcept { return visible_; }
  [[nodiscard]] std::span<const lod_demand> demands() const noexcept { return demands_; }
};

enum class feedback_kind { full, partial, closed };
/** 独立传递的需求批次。对象身份需结合场景和版本解释。 */
class feedback {
  friend class demand_source;
  friend class feedback_cursor;
  std::shared_ptr<const void> origin_, scene_;
  feedback_kind kind_{};
  sync_point point_{};
  std::uint64_t revision_{}, serial_{};
  caors::vector<object_id> scope_;
  caors::vector<lod_demand> entries_;
  feedback() = default;

public:
  [[nodiscard]] feedback_kind kind() const noexcept { return kind_; }
  [[nodiscard]] sync_point applied() const noexcept { return point_; }
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
  [[nodiscard]] std::uint64_t serial() const noexcept { return serial_; }
  /** 返回的范围和条目借用至批次修改或销毁。 */
  [[nodiscard]] std::span<const object_id> scope() const noexcept { return scope_; }
  [[nodiscard]] std::span<const lod_demand> entries() const noexcept { return entries_; }
};
/** 单接收者按来源保管，成功时推进已接收序号。 */
class feedback_cursor {
  friend class demand_source;
  std::shared_ptr<const void> origin_, scene_;
  std::uint64_t serial_{}, epoch_{};
  explicit feedback_cursor(std::shared_ptr<const void> p) : origin_(std::move(p)) {}

public:
  [[nodiscard]] bool accept(const feedback&, const scene&) noexcept;
};
/** 每个视图独占一个来源。跳帧不生成批次，关闭后不可复用。 */
class demand_source {
  std::shared_ptr<const void> origin_ = std::make_shared<int>();
  std::uint64_t serial_{};
  scene_result<feedback> make_batch(const visibility*, feedback_kind, std::span<const object_id>);

public:
  demand_source() = default;
  demand_source(const demand_source&) = delete;
  demand_source& operator=(const demand_source&) = delete;
  [[nodiscard]] feedback_cursor cursor() const { return feedback_cursor(origin_); }
  [[nodiscard]] scene_result<feedback> full(const visibility& v) {
    return make_batch(&v, feedback_kind::full, {});
  }
  /** 仅替换指定对象。范围内没有条目的对象撤销需求。 */
  [[nodiscard]] scene_result<feedback> partial(const visibility& v,
                                               std::span<const object_id> ids) {
    return make_batch(&v, feedback_kind::partial, ids);
  }
  [[nodiscard]] scene_result<feedback> close() {
    return make_batch(nullptr, feedback_kind::closed, {});
  }
};
} // namespace granit::rendering

/** 场景对象可直接作为哈希容器的键。哈希值仅供本次运行查找，不表示身份仍有效。 */
template <> struct std::hash<granit::rendering::object_id> {
  [[nodiscard]] std::size_t operator()(const granit::rendering::object_id& id) const noexcept {
    // 句柄按域、槽位与代次逐字段判等。若以后引入填充，须改用句柄自身的哈希。
    static_assert(std::has_unique_object_representations_v<granit::rendering::object_id>);
    const auto bytes = std::bit_cast<std::array<char, sizeof(id)>>(id);
    return std::hash<std::string_view>{}({bytes.data(), bytes.size()});
  }
};
