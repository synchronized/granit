// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <caors/containers/vector.h>
#include <caors/memory/arena_resource.h>
#include <cmath>
#include <granit/rendering/scene.h>
#include <memory>
#include <mutex>
#include <type_traits>

namespace granit::rendering {
namespace {
using enum scene_issue;
using table = caors::slot_map<std::size_t>;
using math_vec = caors::math::vec3_t<float>;
struct accounting {
  std::mutex mutex;
  snapshot_stats stats{};
  // 槽位和 bytes 只统计在用快照。另留至多一个等长空数组，不持有渲染依赖。
  caors::vector<snapshot_object> spare;
  std::size_t reusable_count{};

  void resize_cache(std::size_t count) noexcept {
    constexpr std::size_t max_bytes = 1024 * 1024;
    caors::vector<snapshot_object> retired;
    std::lock_guard lock(mutex);
    reusable_count = count <= max_bytes / sizeof(snapshot_object) ? count : 0;
    if (spare.capacity() != reusable_count)
      retired.swap(spare);
    // retired 在解锁后才归还存储。
  }
};
bool finite(math_vec v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool valid(const object& item) {
  if (item.levels.empty() || item.levels.front().distance != 0)
    return false;
  for (int col = 0; col < 4; ++col)
    for (int row = 0; row < 4; ++row)
      if (!std::isfinite(item.world[col][row]))
        return false;
  if (auto* s = std::get_if<caors::math::sphere>(&item.bounds)) {
    if (!finite(s->center) || !std::isfinite(s->radius) || s->radius < 0)
      return false;
  } else {
    auto& a = std::get<caors::math::aabb>(item.bounds);
    if (!finite(a.min) || !finite(a.max) || a.min.x > a.max.x || a.min.y > a.max.y ||
        a.min.z > a.max.z)
      return false;
  }
  if (item.animation && !(item.animation->weight >= 0 && item.animation->weight <= 1))
    return false;
  float previous = -1;
  for (auto& level : item.levels) {
    if (!std::isfinite(level.distance) || level.distance <= previous)
      return false;
    previous = level.distance;
    if (level.resident)
      for (auto& part : level.resident->primitives()) {
        if (part.source.required_joints() > item.pose.size())
          return false;
        if (auto frames = part.source.animation_frames();
            frames && (!item.animation || item.animation->first >= frames ||
                       item.animation->target >= frames))
          return false;
      }
    if (level.resident && (level.resident->primitives().empty() ||
                           level.resident->material_slots() > item.materials.size()))
      return false;
  }
  return true;
}
bool same_size(const object& a, const object& b) noexcept {
  return a.levels.size() == b.levels.size() && a.materials.size() == b.materials.size();
}
// 已验证等长。optional 的复制只会调用 mesh 的复制构造或赋值，不更换数组分配器。
void overwrite(object& target, const object& source) noexcept {
  static_assert(std::is_nothrow_copy_constructible_v<mesh> &&
                std::is_nothrow_copy_assignable_v<mesh> &&
                std::is_nothrow_copy_assignable_v<material> &&
                std::is_nothrow_copy_assignable_v<joint_palette> &&
                std::is_nothrow_copy_assignable_v<decltype(object::world)> &&
                std::is_nothrow_copy_assignable_v<decltype(object::bounds)>);
  target.world = source.world;
  target.bounds = source.bounds;
  target.pose = source.pose;
  target.animation = source.animation;
  std::ranges::copy(source.levels, target.levels.begin());
  std::ranges::copy(source.materials, target.materials.begin());
}
template <class F> auto guarded(F fn) -> decltype(fn()) {
#if defined(__cpp_exceptions)
  try {
    return fn();
  } catch (const std::bad_alloc&) {
    return caors::unexpected{allocation_failed};
  }
#else
  return fn();
#endif
}
}
struct scene::state {
  std::unique_ptr<table> ids = std::make_unique<table>();
  caors::vector<snapshot_object> objects;
  sync_point point{};
  std::uint64_t revision{};
  std::shared_ptr<accounting> budget = std::make_shared<accounting>();
  ~state() { budget->resize_cache(0); }
};
struct snapshot::data {
  std::shared_ptr<accounting> budget;
  // 同一版本的嵌套数组共享存储。先析构所有对象，最后释放存储。
  std::optional<caors::arena_resource> storage;
  caors::vector<snapshot_object> objects;
  sync_point point{};
  std::uint64_t revision{};
  std::size_t bytes{};
  ~data() {
    if (!budget)
      return;
    // 最后一个读者可以在其他线程释放。先在锁外析构依赖，再归还空数组。
    objects.clear();
    std::lock_guard lock(budget->mutex);
    if (budget->reusable_count && objects.capacity() == budget->reusable_count &&
        !budget->spare.capacity())
      objects.swap(budget->spare);
    --budget->stats.live;
    budget->stats.bytes -= bytes;
  }
};
scene_result<snapshot> snapshot::create(std::span<const object> items) {
  return guarded([&]() -> scene_result<snapshot> {
    auto s = std::make_shared<data>();
    s->point = {1, 0};
    s->revision = 1;
    if (items.empty())
      return snapshot(std::move(s));
    s->objects.reserve(items.size());
    // 仍由独立槽表签发身份，避免不同快照或场景之间的身份碰撞。
    table ids;
    auto& storage = s->storage.emplace(std::min<std::size_t>(items.size(), 16384) *
                                       (sizeof(lod_level) + sizeof(material)));
    for (const auto& item : items) {
      if (!valid(item))
        return caors::unexpected{invalid_object};
      object_id id;
      id.value_ = ids.emplace(s->objects.size());
      s->objects.push_back(
          {id,
           {item.world, item.bounds, caors::vector<lod_level>(item.levels, &storage),
            caors::vector<material>(item.materials, &storage), item.pose, item.animation}});
    }
    return snapshot(std::move(s));
  });
}
sync_point snapshot::applied() const noexcept { return data_->point; }
std::uint64_t snapshot::revision() const noexcept { return data_->revision; }
std::span<const snapshot_object> snapshot::objects() const noexcept { return data_->objects; }
std::size_t snapshot::holders() const noexcept {
  return static_cast<std::size_t>(data_.use_count());
}
scene::scene(std::size_t limit) : data_(std::make_unique<state>()) {
  data_->budget->stats.capacity = limit;
}
scene::scene(scene&&) noexcept = default;
scene& scene::operator=(scene&&) noexcept = default;
scene::~scene() = default;
sync_point scene::applied() const noexcept { return data_->point; }
std::uint64_t scene::published_revision() const noexcept { return data_->revision; }
snapshot_stats scene::stats() const noexcept {
  std::lock_guard lock(data_->budget->mutex);
  return data_->budget->stats;
}
bool scene::contains(object_id id) const noexcept { return data_->ids->get(id.value_) != nullptr; }
scene_result<caors::vector<object_id>> scene::replace(sync_point point,
                                                      std::span<const object> items) {
  if (point.epoch <= data_->point.epoch)
    return caors::unexpected{invalid_epoch};
  return guarded([&]() -> scene_result<caors::vector<object_id>> {
    auto ids = std::make_unique<table>();
    caors::vector<object_id> created;
    caors::vector<snapshot_object> objects;
    created.reserve(items.size());
    objects.reserve(items.size());
    for (auto& item : items) {
      if (!valid(item))
        return caors::unexpected{invalid_object};
      object_id id;
      id.value_ = ids->emplace(objects.size());
      created.push_back(id);
      objects.push_back({id, item});
    }
    data_->ids.swap(ids);
    data_->objects.swap(objects);
    data_->budget->resize_cache(data_->objects.size());
    data_->point = point;
    return created;
  });
}
scene_result<caors::vector<object_id>> scene::apply(sync_point point,
                                                    std::span<const change> changes) {
  if (!point.epoch || point.epoch != data_->point.epoch)
    return caors::unexpected{invalid_epoch};
  if (data_->point.sequence == UINT64_MAX || point.sequence != data_->point.sequence + 1)
    return caors::unexpected{invalid_sequence};
  return guarded([&]() -> scene_result<caors::vector<object_id>> {
    auto& ids = *data_->ids;
    auto& scratch = caors::thread_scratch();
    caors::arena_scope scope(scratch);
    caors::vector<const change*> edits(data_->objects.size(), scratch);
    bool updates_only = true;
    std::size_t count = 0;
    std::size_t resized = 0;
    for (auto& c : changes) {
      updates_only &= c.op == operation::update;
      if (c.op != operation::remove && !valid(c.value))
        return caors::unexpected{invalid_object};
      if (c.op == operation::create) {
        if (c.id != object_id{})
          return caors::unexpected{invalid_id};
        ++count;
      } else {
        auto* index = ids.get(c.id.value_);
        if ((c.op != operation::update && c.op != operation::remove) || !index || edits[*index])
          return caors::unexpected{invalid_id};
        edits[*index] = &c;
        if (updates_only && !same_size(data_->objects[*index].value, c.value))
          ++resized;
      }
    }
    if (updates_only) {
      // 只有变长对象需要候选副本。所有分配成功后才按输入顺序提交，重复身份已排除。
      static_assert(std::is_nothrow_move_constructible_v<object>);
      caors::vector<object> candidates(scratch);
      auto target = [&](const change& c) -> object& {
        return data_->objects[*ids.get(c.id.value_)].value;
      };
      if (resized) {
        candidates.reserve(resized);
        for (auto& c : changes)
          if (!same_size(target(c), c.value))
            candidates.push_back(c.value);
      }
      std::size_t candidate = 0;
      for (auto& c : changes) {
        auto& current = target(c);
        if (!resized || same_size(current, c.value)) {
          overwrite(current, c.value);
        } else {
          std::destroy_at(&current);
          std::construct_at(&current, std::move(candidates[candidate++]));
        }
      }
      data_->point = point;
      return caors::vector<object_id>{};
    }
    caors::vector<snapshot_object> next;
    next.reserve(edits.size() + count);
    for (std::size_t i = 0; i < edits.size(); ++i) {
      auto& current = data_->objects[i];
      if (!edits[i])
        next.push_back(current);
      else if (edits[i]->op == operation::update)
        next.push_back({current.id, edits[i]->value});
    }
    auto base = next.size();
    for (auto& c : changes)
      if (c.op == operation::create)
        next.push_back({{}, c.value});
    // 首先完成所有可能失败的复制和插入；旧身份直到提交点才被撤销。
    caors::vector<object_id> created;
    created.reserve(count);
    struct rollback {
      table& ids;
      std::span<snapshot_object> added;
      std::size_t inserted{};
      ~rollback() {
        for (auto& row : added.first(inserted))
          ids.erase(row.id.value_);
      }
    } undo{ids, std::span(next).subspan(base)};
    for (std::size_t i = base; i < next.size(); ++i) {
      next[i].id.value_ = ids.emplace(i);
      ++undo.inserted;
      created.push_back(next[i].id);
    }
    undo.inserted = 0;
    for (auto& c : changes)
      if (c.op == operation::remove)
        ids.erase(c.id.value_);
    for (std::size_t i = 0; i < base; ++i)
      *ids.get(next[i].id.value_) = i;
    data_->objects.swap(next);
    data_->budget->resize_cache(data_->objects.size());
    data_->point = point;
    return created;
  });
}
scene_result<snapshot> scene::publish() {
  if (!data_->point.epoch)
    return caors::unexpected{invalid_epoch};
  if (data_->revision == UINT64_MAX)
    return caors::unexpected{exhausted};
  return guarded([&]() -> scene_result<snapshot> {
    auto s = std::make_shared<snapshot::data>();
    const auto object_bytes = data_->objects.size() * sizeof(snapshot_object);
    std::size_t bytes = object_bytes;
    for (auto& row : data_->objects) {
      auto charge = [&](std::size_t count, std::size_t size) {
        if (count > (SIZE_MAX - bytes) / size)
          return false;
        bytes += count * size;
        return true;
      };
      if (!charge(row.value.levels.size(), sizeof(lod_level)) ||
          !charge(row.value.materials.size(), sizeof(material)))
        return caors::unexpected{exhausted};
    }
    // 构造中的快照先占槽，失败时由其析构统一归还。读者可从其他线程释放。
    {
      std::lock_guard lock(data_->budget->mutex);
      auto& stats = data_->budget->stats;
      if (stats.live >= stats.capacity || bytes > SIZE_MAX - stats.bytes)
        return caors::unexpected{capacity};
      s->budget = data_->budget;
      s->objects.swap(s->budget->spare);
      s->bytes = bytes;
      stats.bytes += bytes;
      ++stats.live;
      stats.peak = std::max(stats.peak, stats.live);
      stats.peak_bytes = std::max(stats.peak_bytes, stats.bytes);
    }
    if (!data_->objects.empty()) {
      s->objects.reserve(data_->objects.size());
      // 按已核算的嵌套数组字节数预留，限制大场景的首次块申请。
      auto& storage = s->storage.emplace(std::min<std::size_t>(bytes - object_bytes, 1024 * 1024));
      for (const auto& [id, item] : data_->objects)
        s->objects.push_back(
            {id,
             {item.world, item.bounds, caors::vector<lod_level>(item.levels, &storage),
              caors::vector<material>(item.materials, &storage), item.pose, item.animation}});
    }
    s->point = data_->point;
    s->revision = ++data_->revision;
    return snapshot(std::move(s));
  });
}
scene_result<void> visibility::consume(snapshot source, caors::math::frustum f, math_vec eye) {
  using namespace caors::math;
  if (!source.data_ || !finite(eye))
    return caors::unexpected{invalid_view};
  for (auto* plane : {&f.left, &f.right, &f.top, &f.bottom, &f.near_plane, &f.far_plane}) {
    auto n = plane->normal;
    if (!finite(n) || !std::isfinite(plane->distance))
      return caors::unexpected{invalid_view};
    auto length = std::hypot(double(n.x), double(n.y), double(n.z));
    if (!length)
      return caors::unexpected{invalid_view};
    plane->normal = {float(n.x / length), float(n.y / length), float(n.z / length)};
    plane->distance = static_cast<float>(plane->distance / length);
    if (!std::isfinite(plane->distance))
      return caors::unexpected{invalid_view};
  }
  return guarded([&]() -> scene_result<void> {
    caors::vector<visible_object> visible;
    caors::vector<lod_demand> demands;
    // 按需起步，限制稀疏大场景的首次分配，后续按真实可见数量增长。
    const auto initial = std::min<std::size_t>(source.objects().size(), 512);
    auto rows = source.objects();
    for (std::size_t i = 0; i < rows.size(); ++i) {
      auto& row = rows[i];
      auto& item = row.value;
      if (!std::visit([&](auto& bounds) { return intersects(f, bounds); }, item.bounds))
        continue;
      auto& levels = item.levels;
      std::size_t desired = 0;
      if (levels.size() > 1) {
        vec3_t<double> center{};
        if (auto* s = std::get_if<sphere>(&item.bounds))
          center = vec3_t<double>(s->center);
        else {
          auto& box = std::get<aabb>(item.bounds);
          center = (vec3_t<double>(box.min) + vec3_t<double>(box.max)) * 0.5;
        }
        auto delta = center - vec3_t<double>(eye);
        auto distance = std::hypot(delta.x, delta.y, delta.z);
        while (desired + 1 < levels.size() && distance >= levels[desired + 1].distance)
          ++desired;
      }
      if (!levels[desired].resident) {
        if (demands.empty())
          demands.reserve(initial);
        demands.push_back({row.id, desired});
      }
      std::optional<std::size_t> resident;
      for (auto j = desired; j < levels.size(); ++j)
        if (levels[j].resident) {
          resident = j;
          break;
        }
      for (auto j = desired; !resident && j; --j)
        if (levels[j - 1].resident)
          resident = j - 1;
      if (visible.empty())
        visible.reserve(initial);
      visible.push_back({i, desired, resident});
    }
    source_ = std::move(source);
    visible_.swap(visible);
    demands_.swap(demands);
    return {};
  });
}

scene_result<feedback> demand_source::make_batch(const visibility* v, feedback_kind kind,
                                                 std::span<const object_id> ids) {
  if (!origin_ || (v && !v->source()))
    return caors::unexpected{invalid_view};
  if (v && serial_ == UINT64_MAX - 1)
    return caors::unexpected{exhausted};
  return guarded([&]() -> scene_result<feedback> {
    feedback f;
    f.origin_ = origin_;
    f.kind_ = kind;
    if (v) {
      auto& s = *v->source();
      f.scene_ = s.data_->budget;
      f.point_ = s.applied();
      f.revision_ = s.revision();
      f.scope_.assign(ids.begin(), ids.end());
      for (auto& row : v->visible()) {
        auto id = s.objects()[row.index].id;
        if (kind == feedback_kind::full || std::find(ids.begin(), ids.end(), id) != ids.end())
          f.entries_.push_back({id, row.desired});
      }
    } else
      origin_.reset();
    f.serial_ = ++serial_;
    return f;
  });
}
bool feedback_cursor::accept(const feedback& f, const scene& world) noexcept {
  if (!origin_ || origin_ != f.origin_ || f.serial_ <= serial_)
    return false;
  if (f.kind_ == feedback_kind::closed) {
    origin_.reset();
    scene_.reset();
    return true;
  }
  if (world.data_->budget != f.scene_ || world.applied() != f.point_ ||
      world.published_revision() != f.revision_)
    return false;
  if (f.kind_ == feedback_kind::partial &&
      (serial_ + 1 != f.serial_ || scene_ != f.scene_ || epoch_ != f.point_.epoch))
    return false;
  serial_ = f.serial_;
  scene_ = f.scene_;
  epoch_ = f.point_.epoch;
  return true;
}
} // namespace granit::rendering
