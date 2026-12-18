// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <granit/rendering/draw.h>
namespace granit::rendering {
namespace {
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
TEST_CASE("场景身份、增量强保证和全量替换拒绝旧代", "[lifecycle]") {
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
TEST_CASE("共享快照按版本计费，发布背压不回滚已应用序号", "[lifecycle]") {
  scene world(2);
  object items[] = {placeholder(2), placeholder(2.1f), placeholder(0)};
  items[2].bounds = caors::math::aabb{{-2, -2, -2}, {-1, -1, -1}};
  auto ids = world.replace({1, 0}, items).value();
  view slow, fast;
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
TEST_CASE("快视图先关闭后慢视图仍能跨基线和场景寿命读取旧版本", "[lifecycle]") {
  view slow;
  object_id original;
  {
    scene world(2);
    object items[] = {placeholder(0)};
    original = world.replace({1, 0}, items).value().front();
    REQUIRE(slow.consume(world.publish().value(), box(), {0, 0, 0}).ok());
    {
      view fast;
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
  view peer;
  REQUIRE(peer.consume(*slow.source(), box(), {12, 0, 0}).ok());
  slow = {};
  REQUIRE(peer.demands().size() == 1);
  CHECK(peer.demands().front().id == original);
  CHECK(peer.source()->holders() == 1);
}
TEST_CASE("空绘制批次及实例布局拒绝越界", "[lifecycle]") {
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

TEST_CASE("反馈区分局部撤销、空集、丢包与来源关闭", "[lifecycle]") {
  scene world(1), peer(1);
  object rows[] = {placeholder(0), placeholder(4)};
  auto ids = world.replace({1, 0}, rows).value();
  REQUIRE(peer.replace({1, 0}, rows).ok());
  REQUIRE(peer.publish().ok());
  demand_source a, b;
  auto cursor = a.cursor(), second = b.cursor();
  view v;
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
} // namespace granit::rendering
