// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "timeline.h"

#include <catch2/catch_test_macros.hpp>

#include <new>
#include <type_traits>

namespace granit::gpu::detail {

// 仅测试目标链接此实现。生产状态机使用相同的后端边界。
struct native_task {
  bool ready{};
  bool quiet{};
  bool failed{};
};
namespace {
native_task* latest{};
unsigned live{};
}
native_task* prepare(device_desc, bool, native_task*) noexcept {
  latest = new (std::nothrow) native_task{};
  if (latest)
    ++live;
  return latest;
}
progress advance(native_task& task, bool closing, bool&) noexcept {
  if (closing)
    return {task.quiet ? close_blocker::none : close_blocker::callback};
  if (task.failed)
    return {close_blocker::cleanup, caors::errc::backend_failure, request_stage::device};
  return {
      task.ready ? close_blocker::none : close_blocker::callback, {}, request_stage::device, {512}};
}
void dispose(native_task* task) noexcept {
  --live;
  delete task;
}
} // namespace granit::gpu::detail

namespace {
using namespace granit::gpu;
using granit::gpu::detail::latest;
using granit::gpu::detail::live;

static_assert(!std::is_copy_constructible_v<device>);
static_assert(!std::is_copy_constructible_v<instance>);
static_assert(!std::is_copy_constructible_v<device_request>);

TEST_CASE("取消、缓存成功和移交按取值点排序", "[lifecycle]") {
  for (bool ready : {false, true}) {
    auto root = create_instance().value();
    auto opening = root.request_device();
    latest->ready = ready;
    root.poll();
    opening.cancel();
    auto outcome = opening.try_take();
    REQUIRE(outcome);
    REQUIRE(outcome->failed());
    CHECK(outcome->error().reason.code() == caors::make_error_code(caors::errc::cancelled));
    latest->ready = true;
    root.request_close();
    root.poll();
    CHECK_FALSE(root.close_status().drained());
    CHECK(root.close_status().blocked_on() == close_blocker::callback);
    latest->quiet = true;
    root.poll();
    CHECK(root.close_status().drained());
    CHECK(live == 0);
  }
}

TEST_CASE("旧请求失败后重试，迟到回调与设备丢失各自结算", "[lifecycle]") {
  auto root = create_instance().value();
  auto opening = root.request_device();
  auto* old = latest;
  CHECK_FALSE(opening.try_take());
  old->failed = true;
  root.poll();
  opening.cancel();
  auto failure = opening.try_take();
  REQUIRE(failure);
  REQUIRE(failure->failed());
  CHECK(failure->error().stage == request_stage::device);
  CHECK(failure->error().reason.code() == caors::make_error_code(caors::errc::backend_failure));
  opening = root.request_device();
  latest->ready = true;
  root.poll();
  auto ready = opening.try_take();
  REQUIRE(ready);
  REQUIRE(ready->ok());
  auto owner = std::move(*ready).value();
  auto queue = owner.default_queue();
  opening.cancel();
  old->quiet = true;
  root.poll();
  CHECK(live == 1);
  CHECK(queue.check(owner, queue_operation::graphics).ok());
  latest->failed = true;
  root.poll();
  CHECK(owner.error().failed());
  CHECK(queue.check(owner, queue_operation::compute).failed());
  root.request_close();
  CHECK_FALSE(root.close_status().drained());
  latest->quiet = true;
  root.poll();
  CHECK(owner.close_status().drained());
  CHECK(root.close_status().drained());
  CHECK(root.close_status().error().failed());
  CHECK(live == 0);
}

TEST_CASE("丢弃观察者不丢失清理，超过单轮预算仍能排空", "[lifecycle]") {
  auto root = create_instance().value();
  for (int i = 0; i < 65; ++i) {
    auto pending = root.request_adapter();
    latest->quiet = true;
  }
  auto moved = std::move(root);
  moved.request_close();
  moved.poll();
  CHECK_FALSE(moved.close_status().drained());
  moved.poll();
  moved.poll();
  CHECK(moved.close_status().drained());
  CHECK(live == 0);
}

TEST_CASE("设备缓存成功后在移交前丢失，不能交付失效对象", "[lifecycle]") {
  auto root = create_instance().value();
  auto opening = root.request_device();
  latest->ready = true;
  root.poll();
  latest->failed = true;
  root.poll();
  auto result = opening.try_take();
  REQUIRE(result);
  REQUIRE(result->failed());
  CHECK(result->error().stage == request_stage::device);
  latest->quiet = true;
  root.request_close();
  root.poll();
  CHECK(root.close_status().drained());
  CHECK(live == 0);
}
} // namespace

namespace {
using namespace granit::gpu;
namespace impl = granit::gpu::detail;
struct signal {
  impl::evidence update{};
  impl::submission_evidence admission{impl::submission_evidence::accepted};
  int calls{};
  int retired{};
  int destroyed{};
};
struct staging_page {
  std::array<std::byte, 4096> bytes{};
  std::size_t& charged;
  explicit staging_page(std::size_t& budget) : charged(budget) { charged += bytes.size(); }
  ~staging_page() { charged -= bytes.size(); }
};
struct controlled final : impl::execution {
  signal& input;
  std::shared_ptr<staging_page> payload;
  controlled(signal& s, std::shared_ptr<staging_page> resource)
      : input(s), payload(std::move(resource)) {}
  ~controlled() override { ++input.destroyed; }
  impl::submission_evidence start(impl::native_task&) noexcept override {
    ++input.calls;
    return input.admission;
  }
  impl::evidence inspect() noexcept override { return input.update; }
  void retire() noexcept override {
    ++input.retired;
    payload.reset();
  }
};
impl::batch record(signal& s, std::shared_ptr<staging_page> data = {}) {
  return std::make_unique<controlled>(s, std::move(data));
}
device open_ready(instance& root) {
  auto opening = root.request_device();
  latest->ready = latest->quiet = true;
  root.poll();
  return std::move(*opening.try_take()).value();
}
TEST_CASE("乱序单项完成、前缀缺口和共享保活独立", "[lifecycle]") {
  for (bool fail : {true, false}) {
    std::size_t charged{};
    signal first, second, third;
    auto root = create_instance().value();
    auto left = open_ready(root);
    auto right = open_ready(root);
    auto a = left.default_queue(), b = right.default_queue();
    auto resource = std::make_shared<staging_page>(charged);
    std::weak_ptr<staging_page> retained = resource;
    auto x = record(first, resource), y = record(second, resource), z = record(third, resource);
    auto one = impl::timeline::submit(a, x).observer;
    auto two = impl::timeline::submit(a, y).observer;
    auto other = impl::timeline::submit(b, z).observer;
    REQUIRE((one && two && other));
    auto history = *two;
    two.reset();
    auto point = other->point();
    other.reset();
    resource.reset();
    CHECK(a.reached(point).failed());
    second.update = {caors::errc::success, true};
    third.update = {caors::errc::success, false};
    CHECK_FALSE(history.status());
    root.poll();
    REQUIRE(history.status());
    CHECK_FALSE(history.status()->failed());
    CHECK_FALSE(a.reached(history.point()).value());
    CHECK(b.reached(point).value());
    CHECK(second.destroyed == 1);
    CHECK(third.destroyed == 0);
    first.update = {fail ? caors::errc::backend_failure : caors::errc::success, false};
    root.poll();
    REQUIRE(one->status());
    CHECK(one->status()->failed() == fail);
    if (fail)
      CHECK(a.reached(history.point()).failed());
    else
      CHECK(a.reached(history.point()).value());
    CHECK_FALSE(history.status()->failed());
    first.update = {caors::errc::success, true};
    root.request_close();
    root.poll();
    CHECK(one->status()->failed() == fail);
    CHECK_FALSE(retained.expired());
    CHECK(charged == 4096);
    CHECK(right.close_status().blocked_on() == close_blocker::execution);
    third.update.safe = true;
    root.poll();
    CHECK(retained.expired());
    CHECK(charged == 0);
    root.poll();
    CHECK(root.close_status().drained());
    CHECK(a.reached(history.point()).failed());
    CHECK_FALSE(history.status()->failed());
  }
}
TEST_CASE("先安全后交付、拒绝回滚和不明隔离", "[lifecycle]") {
  signal input;
  impl::native_task task;
  impl::timeline line;
  line.domain = 1;
  auto cmd = record(input);
  input.admission = impl::submission_evidence::rejected_reusable;
  CHECK_FALSE(line.admit(task, cmd).observer);
  CHECK(cmd.has_value());
  CHECK(line.issued == 0);
  input.admission = impl::submission_evidence::accepted;
  auto observed = line.admit(task, cmd).observer;
  REQUIRE(observed);
  input.update.safe = true;
  CHECK(line.poll(false));
  CHECK(input.retired == 1);
  CHECK(input.destroyed == 0);
  CHECK_FALSE(observed->status());
  input.update.outcome = caors::errc::success;
  CHECK_FALSE(line.poll(false));
  CHECK(input.retired == 1);
  CHECK(input.destroyed == 1);
  input.admission = impl::submission_evidence::indeterminate;
  input.update = {};
  cmd = record(input);
  CHECK_FALSE(line.admit(task, cmd).observer);
  CHECK_FALSE(cmd);
  CHECK(line.issued == 1);
  CHECK(line.poll(false));
  cmd = record(input);
  CHECK_FALSE(line.admit(task, cmd).observer);
  CHECK(input.calls == 3);
  input.update.safe = true;
  CHECK_FALSE(line.poll(false));
  CHECK(input.retired == 2);
}
TEST_CASE("耗尽前拒绝且不消费命令", "[lifecycle]") {
  signal input;
  impl::native_task task;
  impl::timeline line;
  line.domain = 1;
  line.prefix = line.issued = UINT64_MAX - line.entries.size() - 1;
  for (std::size_t i = 0; i < line.entries.size(); ++i) {
    auto cmd = record(input);
    REQUIRE(line.admit(task, cmd).observer);
  }
  auto extra = record(input);
  CHECK_FALSE(line.admit(task, extra).observer);
  input.update = {caors::errc::success, true};
  CHECK_FALSE(line.poll(false));
  REQUIRE(line.admit(task, extra).observer);
  CHECK_FALSE(line.poll(false));
  extra = record(input);
  CHECK(line.prefix == UINT64_MAX);
  CHECK_FALSE(line.admit(task, extra).observer);
  CHECK(extra.has_value());
  CHECK(input.calls == 33);
}
}
