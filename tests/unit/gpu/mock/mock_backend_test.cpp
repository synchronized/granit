// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "mock_backend.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

namespace {
using namespace granit::gpu::test;

struct snapshot {
  std::size_t first;
  std::size_t second;
  int releases;
  bool operator==(const snapshot&) const = default;
};

std::vector<snapshot> replay() {
  int releases = 0;
  mock_backend device;
  auto& [a, b] = device.queues;
  command first{std::make_shared<resource>(releases)};
  command shared = first;
  command next{std::make_shared<resource>(releases)};
  REQUIRE(a.submit(first).status == admission::accepted);
  REQUIRE(a.submit(next).status == admission::accepted);
  REQUIRE(b.submit(shared).status == admission::accepted);

  std::vector<snapshot> trace;
  auto record = [&] { trace.push_back({a.completed, b.completed, releases}); };
  record();
  b.complete(1);
  record();
  a.complete(2);
  record();
  a.complete(2);
  record();
  a.complete(1);
  record();
  CHECK(a.history[1].notifications == 1);
  CHECK(a.history[0].notifications == 1);
  CHECK(b.history[0].notifications == 1);
  return trace;
}

TEST_CASE("两队列延迟和乱序通知可重放，完成前缀不跳号", "[mock]") {
  const std::vector<snapshot> expected{{0, 0, 0}, {0, 1, 0}, {0, 1, 1}, {0, 1, 1}, {2, 1, 2}};
  CHECK(replay() == expected);
  CHECK(replay() == expected);
}

TEST_CASE("设备丢失结束观察，迟到回调不能推进成功或提前释放", "[mock]") {
  int releases = 0;
  mock_backend device;
  for (auto& queue : device.queues) {
    command cmd{std::make_shared<resource>(releases)};
    REQUIRE(queue.submit(cmd).status == admission::accepted);
  }
  device.lose_device();
  device.lose_device();
  command retry{std::make_shared<resource>(releases)};
  for (auto& queue : device.queues) {
    queue.complete(1);
    CHECK(queue.completed == 0);
    CHECK(queue.history[0].result == outcome::lost);
    CHECK(queue.history[0].notifications == 1);
    CHECK(queue.submit(retry).status == admission::rejected);
    CHECK(retry.has_value());
  }
  CHECK(releases == 0);
  device.confirm_idle();
  device.confirm_idle();
  CHECK(releases == 2);
  retry.reset();
  CHECK(releases == 3);
}
} // namespace
