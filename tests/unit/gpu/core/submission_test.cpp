// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "command/submission.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

using namespace granit::gpu::detail;

struct retained {
  int& releases;
  ~retained() { ++releases; }
};

using record = std::unique_ptr<retained>;
using slot = std::optional<record>;

TEST_CASE("本地拒绝不调用后端，不覆盖已有在途记录", "[submission]") {
  int calls = 0;
  int released = 0;
  const auto submit = [&](const record&) noexcept {
    ++calls;
    return submission_evidence::accepted;
  };
  slot command{std::make_unique<retained>(released)};
  slot pending;
  const auto* original = command->get();
  const auto unsupported = submit_once(submission_check::unsupported, command, pending, submit);
  CHECK(unsupported.status == admission::unsupported);
  CHECK_FALSE(unsupported.command_consumed);
  CHECK(unsupported.update() == queue_update::rollback);
  CHECK_FALSE(pending);
  const auto invalid = submit_once(submission_check::invalid, command, pending, submit);
  CHECK(invalid.status == admission::rejected);
  CHECK_FALSE(invalid.command_consumed);
  CHECK(invalid.update() == queue_update::rollback);
  CHECK_FALSE(pending);
  pending.emplace(std::make_unique<retained>(released));
  const auto* previous = pending->get();
  const auto busy = submit_once(submission_check::ready, command, pending, submit);
  CHECK(busy.status == admission::rejected);
  CHECK_FALSE(busy.command_consumed);
  REQUIRE(command);
  REQUIRE(pending);
  CHECK(command->get() == original);
  CHECK(pending->get() == previous);
  CHECK(calls == 0);
  CHECK(released == 0);
}

TEST_CASE("未入队时按命令是否被消费决定能否重试", "[submission]") {
  int released = 0;
  slot command{std::make_unique<retained>(released)};
  slot pending;
  const auto* original = command->get();
  const auto retry =
      submit_once(submission_check::ready, command, pending,
                  [](const record&) noexcept { return submission_evidence::rejected_reusable; });
  CHECK(retry.status == admission::rejected);
  CHECK(retry.update() == queue_update::rollback);
  CHECK_FALSE(retry.command_consumed);
  REQUIRE(command);
  CHECK(command->get() == original);
  CHECK_FALSE(pending);
  CHECK(released == 0);

  const auto consumed =
      submit_once(submission_check::ready, command, pending,
                  [](const record&) noexcept { return submission_evidence::rejected_consumed; });
  CHECK(consumed.status == admission::rejected);
  CHECK(consumed.update() == queue_update::rollback);
  CHECK(consumed.command_consumed);
  CHECK_FALSE(command);
  CHECK_FALSE(pending);
  CHECK(released == 1);
}

TEST_CASE("已接纳与接纳不明都保活，只有已接纳才推进计划状态", "[submission]") {
  for (auto outcome : {submission_evidence::accepted, submission_evidence::indeterminate}) {
    int released = 0;
    int calls = 0;
    bool retained_before_submit = false;
    slot command{std::make_unique<retained>(released)};
    const auto* original = command->get();
    slot pending;
    auto submit = [&](const record& owner) noexcept {
      ++calls;
      retained_before_submit = !command && pending && owner.get() == original;
      return outcome;
    };
    const auto result = submit_once(submission_check::ready, command, pending, submit);
    const bool accepted = outcome == submission_evidence::accepted;
    CHECK(result.status == (accepted ? admission::accepted : admission::indeterminate));
    CHECK(result.update() == (accepted ? queue_update::schedule : queue_update::quarantine));
    CHECK(result.command_consumed);
    CHECK(retained_before_submit);
    CHECK_FALSE(command);
    REQUIRE(pending);
    CHECK(pending->get() == original);
    slot next;
    CHECK(submit_once(submission_check::ready, command, next, submit).status ==
          admission::rejected);
    CHECK(calls == 1);
    CHECK(released == 0);
    // 此处由测试代表已取得安全释放证据的队列。
    pending.reset();
    CHECK(released == 1);
  }
}

TEST_CASE("独立调用部分接纳时，后一次拒绝不回滚前一次保活", "[submission]") {
  int released = 0;
  slot first{std::make_unique<retained>(released)};
  slot second{std::make_unique<retained>(released)};
  slot unsubmitted{std::make_unique<retained>(released)};
  slot pending_first;
  slot pending_second;
  const auto accepted =
      submit_once(submission_check::ready, first, pending_first,
                  [](const record&) noexcept { return submission_evidence::accepted; });
  const auto rejected =
      submit_once(submission_check::ready, second, pending_second,
                  [](const record&) noexcept { return submission_evidence::rejected_consumed; });
  CHECK(accepted.update() == queue_update::schedule);
  CHECK(rejected.update() == queue_update::rollback);
  CHECK_FALSE(first);
  CHECK_FALSE(second);
  CHECK(unsubmitted);
  CHECK(pending_first);
  CHECK_FALSE(pending_second);
  CHECK(released == 1);
  pending_first.reset();
  unsubmitted.reset();
  CHECK(released == 3);
}

} // namespace
