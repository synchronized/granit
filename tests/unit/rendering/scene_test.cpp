// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/config.h>
#include <caors/containers/unordered_map.h>
#include <caors/memory/arena_resource.h>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <granit/rendering/draw.h>
#include <granit/rendering/view.h>
#include <limits>
#include <thread>
#include <unordered_set>
namespace granit::rendering {
namespace {
void release_reader(snapshot reader) {
#if !CAORS_PLATFORM_WEB || defined(__EMSCRIPTEN_PTHREADS__)
  std::thread([](snapshot) {}, std::move(reader)).join();
#else
  (void)reader;
#endif
}
object placeholder(float x) {
  object item;
  item.bounds = caors::math::sphere{{x, 0, 0}, 1};
  item.levels = {{0, {}}, {10, {}}};
  return item;
}
caors::math::frustum box() {
  return {{{2, 0, 0}, 2},  {{-2, 0, 0}, 2}, {{0, 1, 0}, 1},
          {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
}
}
TEST_CASE("独立快照复制输入并隔离对象身份", "[rendering_scene]") {
  object items[] = {placeholder(0)};
  auto source = snapshot::create(items).value();
  REQUIRE(source.objects().size() == 1);
  CHECK(source.applied() == sync_point{1, 0});
  scene world(1);
  REQUIRE(world.replace({1, 0}, items).ok());
  CHECK_FALSE(world.contains(source.objects().front().id));
  items[0].levels.clear();
  CHECK(snapshot::create(items).error() == scene_issue::invalid_object);
  visibility camera;
  REQUIRE(camera.consume(source, box(), {}).ok());
  CHECK(camera.visible().size() == 1);
  CHECK(snapshot::create({}).value().objects().empty());
}

TEST_CASE("一次性快照冻结独立数组，跨线程释放不影响取出的对象副本", "[rendering_scene]") {
  object items[] = {placeholder(0), placeholder(1)};
  auto first = snapshot::create(items).value();
  CHECK(first.revision() == 1);
  REQUIRE(first.objects().size() == 2);
  CHECK(first.objects()[0].id != first.objects()[1].id);
  items[1].levels[1].distance = 20;
  auto second = snapshot::create(items).value();
  CHECK(first.objects()[1].id != second.objects()[1].id);
  CHECK(first.objects()[1].value.levels[1].distance == 10);
  CHECK(second.objects()[1].value.levels[1].distance == 20);
  items[1].levels.clear();
  CHECK(snapshot::create(items).error() == scene_issue::invalid_object);
  auto copy = first.objects()[1].value;
  release_reader(std::move(first));
  copy.levels.push_back({30, {}});
  CHECK(copy.levels[1].distance == 10);
}

TEST_CASE("可见对象按身份反查代理，旧快照与新代独立", "[rendering_scene]") {
  scene world(2), peer(1);
  object items[] = {placeholder(0), placeholder(0)};
  auto ids = world.replace({1, 0}, items).value();
  caors::unordered_map<object_id, unsigned> proxies;
  proxies.emplace(ids[0], 17);
  proxies.emplace(ids[1], 23);
  CHECK_FALSE(proxies.contains(object_id{}));
  CHECK_FALSE(proxies.contains(peer.replace({1, 0}, items).value().front()));

  visibility view;
  REQUIRE(view.consume(world.publish().value(), box(), {}).ok());
  REQUIRE(view.visible().size() == 2);
  auto old = view.source()->objects()[view.visible().front().index].id;
  auto proxy = proxies.at(old);
  change remove[] = {{operation::remove, old}};
  REQUIRE(world.apply({1, 1}, remove).ok());
  change create[] = {{operation::create, {}, items[0]}};
  auto next = world.apply({1, 2}, create).value().front();
  CHECK_FALSE(proxies.contains(next));
  proxies.emplace(next, 42);
  auto replacement = world.replace({2, 0}, items).value();
  CHECK_FALSE(proxies.contains(replacement.front()));
  CHECK_FALSE(world.contains(old));
  CHECK(proxies.at(view.source()->objects()[view.visible().front().index].id) == proxy);
  std::unordered_set<object_id> keys{old, old, next, replacement.front(), {}, {}};
  CHECK(keys.size() == 4);
}
TEST_CASE("场景身份、增量强保证和全量替换拒绝旧代", "[rendering_scene]") {
  scene world(2), peer(2);
  object items[] = {placeholder(0), placeholder(2)};
  CHECK(world.publish().failed());
  auto ids = world.replace({1, 5}, items).value();
  auto foreign = peer.replace({1, 5}, items).value();
  CHECK_FALSE(world.contains(foreign[0]));
  change batch[] = {{operation::remove, ids[0]}, {operation::update, foreign[0], items[1]}};
  CHECK(world.apply({1, 7}, batch).error() == scene_issue::invalid_sequence);
  CHECK(world.apply({1, 6}, batch).error() == scene_issue::invalid_id);
  CHECK(world.contains(ids[0]));
  CHECK(world.applied().sequence == 5);
  batch[1].id = ids[0];
  CHECK(world.apply({1, 6}, batch).error() == scene_issue::invalid_id);
  batch[1].id = ids[1];
  batch[1].value.world[1][1] = NAN;
  CHECK(world.apply({1, 6}, batch).error() == scene_issue::invalid_object);
  batch[1].value = items[0];
  REQUIRE(world.apply({1, 6}, batch).ok());
  CHECK_FALSE(world.contains(ids[0]));
  change create[] = {{operation::create, {}, items[1]}};
  auto id = world.apply({1, 7}, create).value().front();
  CHECK(world.contains(id));
  CHECK_FALSE(world.contains(ids[0]));
  auto old = world.publish().value();
  CHECK(old.objects().front().id == ids[1]);
  items[0].levels[1].distance = 0;
  CHECK(world.replace({2, 0}, items).failed());
  CHECK(world.contains(id));
  CHECK(world.replace({2, 0}, {}).ok());
  CHECK_FALSE(world.contains(id));
  CHECK(world.apply({1, 8}, create).error() == scene_issue::invalid_epoch);
  CHECK(world.replace({2, 1}, {}).failed());
  CHECK(old.objects().size() == 2);
}
TEST_CASE("纯更新原子提交且新旧快照不借用线程临时存储", "[rendering_scene]") {
  scene world(3);
  object items[] = {placeholder(0), placeholder(1), placeholder(2)};
  auto ids = world.replace({1, 0}, items).value();
  auto old = world.publish().value();
  auto& scratch = caors::thread_scratch();
  caors::arena_scope outer(scratch);
  const auto before = scratch.statistics().bytes_in_use;
  change edits[] = {{operation::update, ids[2], placeholder(12)},
                    {operation::update, ids[2], placeholder(10)}};
  CHECK(world.apply({1, 1}, edits).error() == scene_issue::invalid_id);
  CHECK(world.applied().sequence == 0);
  CHECK(scratch.statistics().bytes_in_use == before);
  CHECK(std::get<caors::math::sphere>(world.publish().value().objects()[2].value.bounds).center.x ==
        2);
  edits[1].id = ids[0];
  edits[1].value.levels[1].distance = 20;
  REQUIRE(world.apply({1, 1}, edits).value().empty());
  CHECK(scratch.statistics().bytes_in_use == before);
  caors::vector<int> overwrite(4096, -1, scratch);
  auto next = world.publish().value();
  REQUIRE(next.objects().size() == 3);
  for (std::size_t i = 0; i < ids.size(); ++i)
    CHECK(next.objects()[i].id == ids[i]);
  CHECK(next.objects()[0].value.levels[1].distance == 20);
  CHECK(old.objects()[0].value.levels[1].distance == 10);
  CHECK(std::get<caors::math::sphere>(next.objects()[1].value.bounds).center.x == 1);
  CHECK(std::get<caors::math::sphere>(next.objects()[2].value.bounds).center.x == 12);
}
TEST_CASE("混合等长和变长更新在完整验证后提交，旧快照独立释放", "[rendering_scene]") {
  scene world(2);
  object items[] = {placeholder(0), placeholder(1), placeholder(2)};
  auto ids = world.replace({1, 0}, items).value();
  auto first = world.publish().value();
  change edits[] = {{operation::update, ids[2], placeholder(12)},
                    {operation::update, ids[0], placeholder(10)},
                    {operation::update, ids[1], placeholder(11)}};
  edits[0].value.levels.pop_back();
  edits[1].value.world[3][0] = 10;
  edits[1].value.bounds = caors::math::aabb{{9, 0, 0}, {11, 1, 1}};
  edits[2].value.levels.push_back({5, {}});
  REQUIRE(world.apply({1, 1}, edits).error() == scene_issue::invalid_object);
  auto unchanged = world.publish().value();
  CHECK(unchanged.applied().sequence == 0);
  CHECK(unchanged.objects()[2].value.levels.size() == 2);
  CHECK(unchanged.objects()[0].value.world[3][0] == 0);
  edits[2].value.levels.back().distance = 30;
  REQUIRE(world.apply({1, 1}, edits).ok());
  REQUIRE(world.publish().error() == scene_issue::capacity);
  release_reader(std::move(unchanged));
  auto next = world.publish().value();
  CHECK(next.applied().sequence == 1);
  CHECK(next.objects()[0].value.world[3][0] == 10);
  CHECK(std::get<caors::math::aabb>(next.objects()[0].value.bounds).min.x == 9);
  CHECK(next.objects()[1].value.levels.size() == 3);
  CHECK(next.objects()[2].value.levels.size() == 1);
  CHECK(first.objects()[2].value.levels.size() == 2);
  CHECK(first.objects()[0].value.world[3][0] == 0);
  auto detached = next.objects()[1].value;
  release_reader(std::move(next));
  detached.levels.push_back({40, {}});
  CHECK(detached.levels[2].distance == 30);
  REQUIRE(world.apply({1, 2}, {edits, 1}).ok());
  CHECK(world.publish().value().objects()[1].value.levels.back().distance == 30);
}

TEST_CASE("可见列表支持全部裁剪和超出初始容量的需求", "[rendering_scene]") {
  scene world(2);
  caors::vector<object> items(600, placeholder(20));
  REQUIRE(world.replace({1, 0}, items).ok());
  visibility view;
  REQUIRE(view.consume(world.publish().value(), box(), {}).ok());
  CHECK(view.visible().empty());
  CHECK(view.demands().empty());
  items.assign(items.size(), placeholder(0));
  auto ids = world.replace({2, 0}, items).value();
  REQUIRE(view.consume(world.publish().value(), box(), {}).ok());
  REQUIRE(view.visible().size() == items.size());
  REQUIRE(view.demands().size() == items.size());
  CHECK(view.demands().back().id == ids.back());
}
TEST_CASE("最后读者释放后才复用快照数组，空闲存储不占发布额度", "[rendering_scene]") {
  scene world(2);
  object items[]{placeholder(0), placeholder(1)};
  auto ids = world.replace({1, 0}, items).value();
  auto first = world.publish().value();
  auto address = reinterpret_cast<std::uintptr_t>(first.objects().data());
  auto bytes = world.stats().bytes;
  {
    auto reader = first;
    first = world.publish().value();
    CHECK(reader.objects().data() != first.objects().data());
    CHECK(world.publish().error() == scene_issue::capacity);
    CHECK(world.stats().bytes == 2 * bytes);
    release_reader(std::move(reader));
  }
  REQUIRE(world.stats().live == 1);
  CHECK(world.stats().bytes == bytes);
  change patch[] = {{operation::update, ids[0], placeholder(8)}};
  REQUIRE(world.apply({1, 1}, patch).ok());
  auto next = world.publish().value();
  CHECK(reinterpret_cast<std::uintptr_t>(next.objects().data()) == address);
  CHECK(next.revision() == 3);
  CHECK(std::get<caors::math::sphere>(first.objects()[0].value.bounds).center.x == 0);
  CHECK(std::get<caors::math::sphere>(next.objects()[0].value.bounds).center.x == 8);
}
TEST_CASE("场景缩容后旧读者归还数组不干扰新快照", "[rendering_scene]") {
  scene world(2);
  object items[]{placeholder(0), placeholder(1), placeholder(2)};
  auto ids = world.replace({1, 0}, items).value();
  {
    auto old = world.publish().value();
    REQUIRE(world.publish().ok());
    change remove[] = {{operation::remove, ids[1]}, {operation::remove, ids[2]}};
    REQUIRE(world.apply({1, 1}, remove).ok());
    REQUIRE(old.objects().size() == 3);
    CHECK(old.objects()[2].id == ids[2]);
  }
  CHECK(world.stats().live == 0);
  CHECK(world.stats().bytes == 0);
  {
    auto small = world.publish().value();
    REQUIRE(small.objects().size() == 1);
    CHECK(small.objects().front().id == ids[0]);
    CHECK(world.stats().bytes == sizeof(snapshot_object) + 2 * sizeof(lod_level));
  }
  REQUIRE(world.replace({2, 0}, {}).ok());
  auto empty = world.publish().value();
  CHECK(empty.objects().empty());
  CHECK(world.stats().bytes == 0);
}
TEST_CASE("共享快照按版本计费，发布背压不回滚已应用序号", "[rendering_scene]") {
  scene world(2);
  object items[] = {placeholder(2), placeholder(2.1f), placeholder(0)};
  items[2].bounds = caors::math::aabb{{-2, -2, -2}, {-1, -1, -1}};
  auto ids = world.replace({1, 0}, items).value();
  visibility slow, fast;
  {
    auto first = world.publish().value();
    auto bytes = world.stats().bytes;
    REQUIRE(slow.consume(first, box(), {0, 0, 0}).ok());
    REQUIRE(fast.consume(first, box(), {12, 0, 0}).ok());
    CHECK(first.holders() == 3);
    CHECK(world.stats().bytes == bytes);
    REQUIRE(slow.visible().size() == 2);
    REQUIRE(fast.visible().size() == 2);
    CHECK(slow.visible()[0].desired == 0);
    CHECK(fast.visible()[0].desired == 1);
    CHECK_FALSE(fast.visible()[0].resident);
    CHECK(fast.demands()[0].id == ids[0]);
    auto invalid = box();
    invalid.top.normal = {0, 0, 0};
    CHECK(fast.consume(first, invalid, {0, 0, 0}).failed());
    CHECK(fast.visible()[0].desired == 1);
  }
  change remove[] = {{operation::remove, ids[0]}};
  REQUIRE(world.apply({1, 1}, remove).ok());
  REQUIRE(fast.consume(world.publish().value(), box(), {0, 0, 0}).ok());
  CHECK(world.stats().live == 2);
  CHECK(world.stats().peak == 2);
  CHECK(world.stats().peak_bytes == world.stats().bytes);
  REQUIRE(world.apply({1, 2}, {}).ok());
  CHECK(world.publish().error() == scene_issue::capacity);
  CHECK(world.applied().sequence == 2);
  CHECK(world.applied().sequence != fast.source()->applied().sequence);
  CHECK(world.published_revision() == 2);
  CHECK(world.apply({1, 2}, {}).failed());
  slow = {};
  CHECK(world.stats().live == 1);
  auto next = world.publish().value();
  CHECK(next.applied().sequence == 2);
  CHECK(next.revision() == 3);
}
TEST_CASE("快视图先关闭后慢视图仍能跨基线和场景寿命读取旧版本", "[rendering_scene]") {
  visibility slow;
  object_id original;
  {
    scene world(2);
    object items[] = {placeholder(0)};
    original = world.replace({1, 0}, items).value().front();
    REQUIRE(slow.consume(world.publish().value(), box(), {0, 0, 0}).ok());
    {
      visibility fast;
      REQUIRE(fast.consume(*slow.source(), box(), {12, 0, 0}).ok());
      CHECK(slow.source()->holders() == 2);
      REQUIRE(world.replace({2, 0}, items).ok());
      CHECK_FALSE(world.contains(original));
      REQUIRE(fast.consume(world.publish().value(), box(), {12, 0, 0}).ok());
      CHECK(slow.source()->holders() == 1);
      REQUIRE(world.apply({2, 1}, {}).ok());
      CHECK(world.publish().error() == scene_issue::capacity);
    }
    CHECK(world.stats().live == 1);
    auto next = world.publish().value();
    CHECK(next.revision() == 3);
    CHECK(next.applied() == sync_point{2, 1});
  }
  REQUIRE(slow.source() != nullptr);
  CHECK(slow.source()->applied() == sync_point{1, 0});
  REQUIRE(slow.source()->objects().size() == 1);
  CHECK(slow.source()->objects().front().id == original);
  visibility peer;
  REQUIRE(peer.consume(*slow.source(), box(), {12, 0, 0}).ok());
  slow = {};
  REQUIRE(peer.demands().size() == 1);
  CHECK(peer.demands().front().id == original);
  CHECK(peer.source()->holders() == 1);
}
TEST_CASE("空绘制批次及实例布局拒绝越界", "[rendering_scene]") {
  draw_list list;
  CHECK(list.sort({}).ok());
  CHECK(list.batches(1).value().empty());
  CHECK(list.batches(0).failed());
  CHECK(list.batches({80, 0, 79}).failed());
  CHECK(list.batches({0, 0, 80}).failed());
  CHECK(list.batches({80, 16, SIZE_MAX}).value().empty());
  CHECK(list.pack_instances({}, {SIZE_MAX, 1}).failed());
  CHECK(list.pack_instances({}, {0, 0}).failed());
  CHECK(list.pack_instances({0, 0, 0}).failed());
  CHECK(list.pack_instances({64, SIZE_MAX, 0}).failed());
  CHECK(list.pack_instances({65, 0, 65}).failed());
  CHECK(list.pack_instances({64, 0, 0}).value().view().empty());
}

TEST_CASE("反馈区分局部撤销、空集、丢包与来源关闭", "[rendering_scene]") {
  scene world(1), peer(1);
  object rows[] = {placeholder(0), placeholder(4)};
  auto ids = world.replace({1, 0}, rows).value();
  REQUIRE(peer.replace({1, 0}, rows).ok());
  REQUIRE(peer.publish().ok());
  demand_source a, b;
  auto cursor = a.cursor(), second = b.cursor();
  visibility v;
  CHECK(a.full(v).failed());
  REQUIRE(v.consume(world.publish().value(), box(), {0, 0, 0}).ok());
  auto batch = a.full(v).value();
  REQUIRE(batch.entries().size() == 1);
  CHECK(batch.entries()[0].id == ids[0]);
  CHECK_FALSE(cursor.accept(batch, peer));
  CHECK_FALSE(second.accept(batch, world));
  REQUIRE(cursor.accept(batch, world));
  CHECK_FALSE(cursor.accept(batch, world));
  auto patch = a.partial(v, std::span(ids).last(1)).value();
  CHECK(patch.scope().size() == 1);
  CHECK(patch.entries().empty());
  REQUIRE(cursor.accept(patch, world));
  REQUIRE(a.partial(v, ids).ok());
  CHECK_FALSE(cursor.accept(a.partial(v, ids).value(), world));
  auto late = a.full(v).value();
  v = {};
  CHECK(world.stats().live == 0);
  REQUIRE(world.apply({1, 1}, {}).ok());
  CHECK_FALSE(cursor.accept(late, world));
  REQUIRE(world.replace({2, 0}, {}).ok());
  REQUIRE(v.consume(world.publish().value(), box(), {0, 0, 0}).ok());
  CHECK_FALSE(cursor.accept(a.partial(v, ids).value(), world));
  auto empty = a.full(v).value();
  CHECK(empty.entries().empty());
  CHECK(empty.kind() == feedback_kind::full);
  REQUIRE(cursor.accept(empty, world));
  auto delayed = a.full(v).value();
  auto closed = a.close().value();
  CHECK(cursor.accept(closed, peer));
  CHECK_FALSE(cursor.accept(delayed, world));
  CHECK_FALSE(a.close().ok());
  CHECK(second.accept(b.full(v).value(), world));
}

TEST_CASE("通用视图按输出独立剔除，移轴与逆矩阵使用同一投影", "[rendering_scene]") {
  scene world(1);
  object items[] = {placeholder(0), placeholder(2.25f)};
  for (auto& item : items)
    std::get<caors::math::sphere>(item.bounds).radius = .01f;
  REQUIRE(world.replace({1, 0}, items).ok());
  auto source = world.publish().value();
  view left, right;
  camera c{.eye = {0, 0, 3}, .orthographic_height = 2.f};
  REQUIRE(left.consume(source, c, {200, 100}).ok());
  REQUIRE(left.objects().visible().size() == 1);
  CHECK(left.objects().visible()[0].desired == 0);
  c.horizontal_shift = -.25f;
  c.eye.z = 12;
  REQUIRE(right.consume(source, c, {200, 100}, viewport{200, 100}).ok());
  REQUIRE(right.objects().visible().size() == 2);
  CHECK(right.objects().visible()[0].desired == 1);
  CHECK(left.objects().visible().size() == 1);
  CHECK(left.viewpoint().eye.z == 3);
  REQUIRE(right.consume(source, c, {100, 100}).ok());
  CHECK(right.objects().visible().size() == 1);
  for (bool perspective : {false, true}) {
    if (perspective)
      c.orthographic_height.reset();
    REQUIRE(right.consume(source, c, {200, 100}).ok());
    auto clip = right.view_projection() * caors::math::vec4{0, 0, 0, 1};
    CHECK(std::abs(clip.x / clip.w - c.horizontal_shift) < .00001f);
    auto point = right.inverse_view_projection() * clip;
    CHECK(std::abs(point.z / point.w) < .001f);
    CHECK(clip.z > 0);
    CHECK(clip.z < clip.w);
  }
}

TEST_CASE("视图更新拒绝退化输入，保留整份上次观察", "[rendering_scene]") {
  scene world(2);
  object items[]{placeholder(0)};
  REQUIRE(world.replace({1, 0}, items).ok());
  auto source = world.publish().value();
  view observed;
  CHECK_FALSE(observed.objects().source());
  REQUIRE(observed.consume(source, {.eye = {0, 0, 2}}, {16, 9}).ok());
  REQUIRE(world.replace({2, 0}, {}).ok());
  auto next = world.publish().value();
  auto original = observed.view_projection();
  for (auto bad :
       {camera{.forward = {}}, camera{.up = {0, 0, 1}}, camera{.near_distance = 0},
        camera{.far_distance = .01f}, camera{.vertical_fov = 4}, camera{.orthographic_height = 0.f},
        camera{.horizontal_shift = std::numeric_limits<float>::infinity()}}) {
    CHECK(observed.consume(next, bad, {8, 8}).error() == scene_issue::invalid_view);
  }
  CHECK(observed.consume(next, {}, {0, 9}).failed());
  CHECK(observed.consume(next, {}, {16, 9}, viewport{8, 9}).failed());
  CHECK(observed.consume(next, {}, {16, 9}, viewport{16, 9, 1, 0}).failed());
  CHECK(observed.area() == viewport{16, 9});
  CHECK(observed.viewpoint().eye.z == 2);
  CHECK(observed.view_projection() == original);
  REQUIRE(observed.objects().source());
  CHECK(observed.objects().source()->revision() == source.revision());
  CHECK(observed.objects().visible().size() == 1);
  REQUIRE(observed.consume(next, {}, {8, 8}).ok());
  CHECK(observed.objects().visible().empty());
  auto moved = std::move(observed);
  CHECK_FALSE(observed.objects().source());
  REQUIRE(moved.objects().source());
  auto transferred = std::move(next);
  CHECK(observed.consume(next, {}, {8, 8}).error() == scene_issue::invalid_view);
  CHECK(observed.consume(transferred, {}, {8, 8}).ok());
}
} // namespace granit::rendering
