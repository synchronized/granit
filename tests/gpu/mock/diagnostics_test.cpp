// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "mock_backend.h"

#include <caors/diagnostics/log_buffer.h>
#include <catch2/catch_test_macros.hpp>

namespace {
using namespace granit::gpu::test;

struct capture final : caors::log_sink {
  operation_id id{};
  bool matched = false;
  void write(const caors::log_record& record) noexcept override {
    id = {record.context.trace, record.context.span};
    matched = record.level == caors::log_level::error && record.category == "granit.gpu" &&
              record.source == "submission_rejected";
  }
};

TEST_CASE("拒绝和重试有独立身份，日志可在设备销毁后读取", "[diagnostics]") {
  caors::log_buffer buffer(1, 256);
  caors::logger logger;
  logger.set_sink(&buffer);
  int releases = 0;
  operation_id rejected{};
  {
    mock_backend device(42, &logger);
    auto& queue = device.queues[0];
    auto cmd = create_command(releases);
    REQUIRE(queue.submit(cmd, fault::reject_reusable).status == admission::rejected);
    REQUIRE(queue.rejection);
    CHECK(queue.rejection->reason == backend_failure::rejected);
    rejected = queue.rejection->id;
    CHECK(rejected.device == 42);
    CHECK(rejected.operation != 0);
    REQUIRE(queue.submit(cmd).status == admission::accepted);
    CHECK_FALSE(queue.rejection);
    CHECK(queue.history[0].id != rejected);
    queue.complete(1);
    CHECK(releases == 1);
  }
  capture sink;
  REQUIRE(buffer.drain(sink) == 1);
  CHECK(sink.matched);
  CHECK(sink.id == rejected);
}

TEST_CASE("禁用、关闭和满载日志均保留设备故障及独立清理路径", "[diagnostics]") {
  enum class mode { disabled, closed, full };
  for (auto state : {mode::disabled, mode::closed, mode::full}) {
    caors::log_buffer buffer(1, 256);
    caors::logger logger;
    if (state != mode::disabled) {
      logger.set_sink(&buffer);
    }
    if (state == mode::closed) {
      buffer.close();
    } else if (state == mode::full) {
      logger.info("occupied");
      REQUIRE(buffer.flush() == 1);
    }
    int releases = 0;
    mock_backend device(73, &logger);
    auto& [a, b] = device.queues;
    auto first = create_command(releases);
    auto second = create_command(releases);
    REQUIRE(a.submit(first).status == admission::accepted);
    REQUIRE(b.submit(second).status == admission::accepted);
    const auto& x = a.history[0];
    const auto& y = b.history[0];
    a.complete(1, fault::delivery);
    device.lose_device();
    device.lose_device();
    REQUIRE(x.error);
    REQUIRE(y.error);
    CHECK(x.error->reason == backend_failure::delivery_failed);
    CHECK(y.error->reason == backend_failure::device_lost);
    CHECK(x.error->id == x.id);
    CHECK(y.error->id == y.id);
    CHECK(x.id.device == 73);
    CHECK(y.id.device == 73);
    CHECK(x.id.operation != y.id.operation);
    CHECK(x.notifications == 1);
    CHECK(y.notifications == 1);
    CHECK(releases == 0);
    device.confirm_idle();
    device.confirm_idle();
    CHECK(releases == 2);
    CHECK(a.completed == 0);
    CHECK(b.completed == 0);
    if (state == mode::disabled) {
      CHECK_FALSE(logger.enabled(caors::log_level::error));
      CHECK(buffer.flush() == 0);
    } else {
      const auto reason = state == mode::closed ? caors::log_drop::closed : caors::log_drop::full;
      CHECK(buffer.dropped(reason) == 2);
    }
  }
}

TEST_CASE("未发布序号的错误和回调登记失败可按设备代区分", "[diagnostics]") {
  int releases = 0;
  mock_backend old_device(15);
  mock_backend new_device(16);
  auto& a = old_device.queues[0];
  auto& b = new_device.queues[0];
  auto first = create_command(releases);
  auto second = create_command(releases);
  REQUIRE(a.submit(first, fault::unknown).status == admission::indeterminate);
  REQUIRE(b.submit(second, fault::registration).status == admission::accepted);
  REQUIRE(a.history[0].error);
  REQUIRE(b.history[0].error);
  const auto x = *a.history[0].error;
  const auto y = *b.history[0].error;
  CHECK(x.reason == backend_failure::admission_unknown);
  CHECK(y.reason == backend_failure::registration_failed);
  CHECK(x.id.operation == y.id.operation);
  CHECK(x.id.device == 15);
  CHECK(y.id.device == 16);
  old_device.confirm_idle();
  CHECK(releases == 1);
  new_device.confirm_idle();
  CHECK(releases == 2);
}
} // namespace
