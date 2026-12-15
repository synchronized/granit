// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "mock_backend.h"
#include "resource_table.h"

#include <catch2/catch_test_macros.hpp>

#include <memory_resource>
#include <type_traits>

namespace {
using namespace granit::gpu::test;
using table = resource_table<resource>;
struct other_resource {};
static_assert(!std::is_same_v<table::ref, resource_table<other_resource>::ref>);

TEST_CASE("跨设备和同址重建均拒绝旧资源身份", "[resource]") {
  int releases = 0;
  std::optional<table> first(std::in_place);
  table second;
  const auto old = first->publish(std::make_shared<resource>(releases));
  const auto other = second.publish(std::make_shared<resource>(releases));
  CHECK_FALSE(first->retain({}));
  CHECK_FALSE(first->retain(other));
  CHECK_FALSE(second.retain(old));
  CHECK_FALSE(second.release(old));
  REQUIRE(first->retain(old));
  const auto* address = &*first;
  first.emplace();
  CHECK(&*first == address);
  CHECK(releases == 1);
  const auto fresh = first->publish(std::make_shared<resource>(releases));
  CHECK_FALSE(first->retain(old));
  CHECK_FALSE(first->release(old));
  CHECK(first->retain(fresh));
  CHECK(second.retain(other));
  CHECK(first->release(fresh));
  CHECK(second.release(other));
  CHECK(releases == 3);
}

TEST_CASE("创建失败不发布记录，不影响已存在的资源", "[resource]") {
  int releases = 0;
  table device;
  const auto live = device.publish(std::make_shared<resource>(releases));
  auto failed = create_command(releases, fault::create);
  const auto invalid = device.publish(failed.value_or(nullptr));
  CHECK(invalid == table::ref{});
  CHECK_FALSE(device.retain(invalid));
  CHECK(releases == 1);
  CHECK(device.retain(live));
  CHECK(device.release(live));
  CHECK(releases == 2);
}

#if defined(__cpp_exceptions) && !defined(__EMSCRIPTEN__)
TEST_CASE("表分配失败释放已取得的底层记录", "[resource]") {
  int releases = 0;
  table device(std::pmr::null_memory_resource());
  CHECK_THROWS_AS(static_cast<void>(device.publish(std::make_shared<resource>(releases))),
                  std::bad_alloc);
  CHECK(releases == 1);
}
#endif

TEST_CASE("删除和槽位复用不影响已录制的保活或被搬移的记录", "[resource]") {
  int releases = 0;
  table device;
  const auto first = device.publish(std::make_shared<resource>(releases));
  const auto second = device.publish(std::make_shared<resource>(releases));
  auto retained = device.retain(first);
  REQUIRE(retained);
  auto* survivor = device.retain(second).get();
  CHECK(device.release(first));
  CHECK_FALSE(device.release(first));
  CHECK(device.retain(second).get() == survivor);
  const auto replacement = device.publish(std::make_shared<resource>(releases));
  CHECK_FALSE(device.retain(first));
  CHECK_FALSE(device.release(first));
  CHECK(device.retain(replacement) != retained);
  CHECK(releases == 0);
  retained.reset();
  CHECK(releases == 1);
  CHECK(device.release(second));
  CHECK(device.release(replacement));
  CHECK(releases == 3);
}
} // namespace
