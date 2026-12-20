// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

namespace {
static_assert(!std::is_copy_constructible_v<command_encoder>);
static_assert(!std::is_copy_constructible_v<command_buffer>);
TEST_CASE("流式接纳有界，普通提交可用且容量一能轮转", "[submission]") {
  for (unsigned capacity : {1u, 2u, 4u}) {
    CAPTURE(capacity);
    auto root = create_instance().value();
    auto opening = root.request_device({.submission_capacity = capacity});
    latest->ready = latest->quiet = true;
    root.poll();
    auto gpu = std::move(*opening.try_take()).value();
    auto q = gpu.default_queue();
    auto request = gpu.request_buffer({16, buffer_usage::copy_dst | buffer_usage::copy_src});
    root.poll();
    auto target = std::move(*request.try_take()).value();
    auto make = [&](unsigned kind) {
      auto encoder = gpu.create_command_encoder().value();
      impl::latest_commands->safe = true;
      std::array<std::byte, 16> bytes{};
      if (kind == 0)
        REQUIRE(encoder.upload_buffer(target.ref(), 0, bytes).ok());
      else if (kind == 1)
        REQUIRE(encoder.read_buffer(target.ref(), 0, 16).ok());
      else
        REQUIRE(encoder.clear_buffer(target.ref(), 0, 16).ok());
      return std::move(encoder).finish().value();
    };
    for (unsigned round = 0; round < 32; ++round) {
      auto start = latest->submits;
      auto limit = capacity == 1 ? 1u : capacity - 1;
      impl::simulated_commands* delayed = nullptr;
      for (unsigned i = 0; i < limit; ++i) {
        auto cmd = make(i % 2);
        if (limit > 1 && i == 0) {
          delayed = impl::latest_commands;
          delayed->safe = false;
        }
        REQUIRE(q.submit(cmd).status == submit_status::accepted);
      }
      // 后续载荷已退休，等待前缀的记录仍应计入流式配额。
      if (delayed)
        root.poll();
      auto blocked = make(1);
      auto full = q.submit(blocked);
      REQUIRE(full.status == submit_status::rejected_reusable);
      CHECK(full.issue == submit_issue::capacity);
      CHECK(full.reason.code() == caors::make_error_code(caors::errc::pending));
      CHECK_FALSE(blocked.empty());
      CHECK(latest->submits == start + limit);
      auto ordinary = make(2);
      if (capacity == 1) {
        REQUIRE(q.submit(ordinary).issue == submit_issue::capacity);
        root.poll();
      }
      REQUIRE(q.submit(ordinary).status == submit_status::accepted);
      if (delayed)
        delayed->safe = true;
      root.poll();
      REQUIRE(q.submit(blocked).status == submit_status::accepted);
      CHECK(latest->submits == start + limit + 2);
      root.poll();
    }
    target.reset();
    root.request_close();
    for (unsigned i = 0; i < 6; ++i)
      root.poll();
    CHECK(root.close_status().drained());
  }
}

TEST_CASE("提交容量耗尽后保留命令并可在推进后重试", "[submission]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto q = gpu.default_queue();
  auto pending = gpu.request_buffer({256, buffer_usage::copy_dst});
  root.poll();
  auto target = std::move(*pending.try_take()).value();
  auto open = [&] {
    auto encoder = gpu.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(target.ref(), 0, 256).ok());
    return std::move(encoder).finish().value();
  };
  for (unsigned i = 0; i < 32; ++i) {
    auto cmd = open();
    impl::latest_commands->safe = true;
    REQUIRE(q.submit(cmd).status == submit_status::accepted);
  }
  auto cmd = open();
  impl::latest_commands->safe = true;
  auto full = q.submit(cmd);
  REQUIRE(full.status == submit_status::rejected_reusable);
  CHECK(full.issue == submit_issue::capacity);
  CHECK(full.reason.code() == caors::make_error_code(caors::errc::pending));
  REQUIRE_FALSE(cmd.empty());
  root.poll();
  CHECK(q.submit(cmd).status == submit_status::accepted);
  target.reset();
  root.request_close();
  for (unsigned i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("公开提交区分可重试拒绝、已消费拒绝和接纳不明", "[submission]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto q = gpu.default_queue();
  auto pending = gpu.request_buffer({256, buffer_usage::copy_dst});
  root.poll();
  auto target = std::move(*pending.try_take()).value();
  auto open = [&] {
    auto encoder = gpu.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(target.ref(), 0, 256).ok());
    return std::move(encoder).finish().value();
  };
  auto work = open();
  impl::latest_commands->decision = impl::submission_evidence::rejected_reusable;
  CHECK(q.submit(work).status == submit_status::rejected_reusable);
  REQUIRE_FALSE(work.empty());
  impl::latest_commands->decision = impl::submission_evidence::rejected_consumed;
  CHECK(q.submit(work).status == submit_status::rejected_consumed);
  REQUIRE(work.empty());
  work = open();
  target.reset();
  auto* record = impl::latest_commands;
  record->decision = impl::submission_evidence::indeterminate;
  auto receipt = q.submit(work);
  CHECK(receipt.status == submit_status::indeterminate);
  CHECK(receipt.issue == submit_issue::admission_unknown);
  CHECK(receipt.reason.failed());
  CHECK_FALSE(receipt.observer);
  CHECK(work.empty());
  root.request_close();
  root.poll();
  CHECK(gpu.close_status().blocked_on() == close_blocker::safety);
  REQUIRE(record->uses.size() == 1);
  CHECK(record->uses.front().target.use_count() == 1);
  record->safe = true;
  for (unsigned i = 0; i < 5; ++i)
    root.poll();
  CHECK(root.close_status().drained());
  CHECK(gpu.close_status().first_fault() == close_fault::admission_unknown);
}
}
