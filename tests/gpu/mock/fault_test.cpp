// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "mock_backend.h"

#include <catch2/catch_test_macros.hpp>

namespace {
using namespace granit::gpu::test;

TEST_CASE("创建中断回收部分资源，预留或提交拒绝不留下序号空洞", "[fault]") {
  int releases = 0;
  mock_queue queue;
  CHECK_FALSE(create_command(releases, fault::create));
  CHECK(releases == 1);
  auto cmd = create_command(releases);
  for (auto inject : {fault::reserve, fault::reject_reusable, fault::reject_consumed}) {
    const auto before = queue.calls;
    const auto result = queue.submit(cmd, inject);
    CHECK(result.status == admission::rejected);
    CHECK(result.command_consumed == (inject == fault::reject_consumed));
    CHECK(cmd.has_value() == !result.command_consumed);
    CHECK(queue.submitted == 0);
    CHECK_FALSE(queue.history[0].retained);
    CHECK(queue.history[0].notifications == 0);
    CHECK(releases == (result.command_consumed ? 2 : 1));
    CHECK(queue.calls == before + (inject == fault::reserve ? 0 : 1));
  }
  cmd = create_command(releases);
  REQUIRE(queue.submit(cmd).status == admission::accepted);
  CHECK(queue.submitted == 1);
  queue.complete(1);
  CHECK(queue.completed == 1);
  CHECK(queue.history[0].notifications == 1);
  CHECK(releases == 3);
}

TEST_CASE("接纳不明或回调失败只报告一次，未受影响的队列仍能完成", "[fault]") {
  for (auto inject : {fault::unknown, fault::registration, fault::delivery}) {
    int releases = 0;
    mock_backend device;
    auto& [a, b] = device.queues;
    auto cmd = create_command(releases);
    const auto result = a.submit(cmd, inject);
    const bool unknown = inject == fault::unknown;
    REQUIRE(result.status == (unknown ? admission::indeterminate : admission::accepted));
    REQUIRE(result.command_consumed);
    CHECK_FALSE(cmd);
    CHECK(a.submitted == (unknown ? 0U : 1U));
    auto& entry = a.history[0];
    if (inject == fault::delivery) {
      CHECK(entry.notifications == 0);
      a.complete(1, inject);
    }
    const auto expected = unknown ? outcome::unknown : outcome::callback_failed;
    CHECK(entry.result == expected);
    CHECK(entry.notifications == 1);
    REQUIRE(entry.retained);
    auto next = create_command(releases);
    CHECK(a.submit(next).status == admission::rejected);
    CHECK(a.calls == 1);
    REQUIRE(b.submit(next).status == admission::accepted);
    b.complete(1);
    CHECK(b.completed == 1);
    CHECK(releases == 1);
    a.complete(1);
    device.lose_device();
    a.complete(1, fault::delivery);
    CHECK(a.completed == 0);
    CHECK(entry.notifications == 1);
    CHECK(entry.result == expected);
    CHECK(b.history[0].result == outcome::success);
    CHECK(releases == 1);
    device.confirm_idle();
    device.confirm_idle();
    CHECK_FALSE(entry.retained);
    CHECK(releases == 2);
  }
}
} // namespace
