// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "device_backend.h"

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
