// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "submission.h"

#include <array>
#include <cstddef>
#include <memory>

namespace granit::gpu::test {

using namespace granit::gpu::detail;

struct resource {
  int& releases;
  ~resource() { ++releases; }
};
using command = std::optional<std::shared_ptr<resource>>;

enum class fault {
  none,
  create,
  reserve,
  reject_reusable,
  reject_consumed,
  unknown,
  registration,
  delivery
};

inline command create_command(int& releases, fault inject = fault::none) {
  auto owner = std::make_shared<resource>(releases);
  // 模拟取得底层资源后、发布命令前失败。
  if (inject == fault::create) {
    return std::nullopt;
  }
  return owner;
}

enum class outcome { pending, success, lost, unknown, callback_failed };

struct observation {
  command retained;
  outcome result = outcome::pending;
  int notifications = 0;

  void settle(outcome value) noexcept {
    if (result == outcome::pending) {
      result = value;
      ++notifications;
    }
  }
};

// 仅由测试线程驱动。每条队列的序号从 1 起算，保留历史以检查乱序及重复通知。
struct mock_queue {
  std::array<observation, 8> history{};
  std::size_t submitted = 0;
  std::size_t completed = 0;
  bool stopped = false;

  int calls = 0;

  submission_result submit(command& cmd, fault inject = fault::none) noexcept {
    if (stopped || submitted == history.size() || !cmd || !*cmd) {
      return {admission::rejected, false};
    }
    auto& entry = history[submitted];
    const auto check =
        inject == fault::reserve ? submission_check::invalid : submission_check::ready;
    auto result = submit_once(check, cmd, entry.retained, [&](const auto&) noexcept {
      ++calls;
      if (inject == fault::reject_reusable) {
        return submission_evidence::rejected_reusable;
      }
      if (inject == fault::reject_consumed) {
        return submission_evidence::rejected_consumed;
      }
      if (inject == fault::unknown) {
        return submission_evidence::indeterminate;
      }
      return submission_evidence::accepted;
    });
    if (result.update() == queue_update::quarantine) {
      // 未发布序号的记录仍占据预留槽，直到故障清理取得安全证据。
      stopped = true;
      entry.settle(outcome::unknown);
    } else if (result.update() == queue_update::schedule) {
      ++submitted;
      if (inject == fault::registration) {
        entry.settle(outcome::callback_failed);
        stopped = true;
      }
    }
    return result;
  }

  void complete(std::size_t serial, fault inject = fault::none) noexcept {
    if (!serial || serial > submitted) {
      return;
    }
    auto& entry = history[serial - 1];
    if (entry.result != outcome::pending) {
      return;
    }
    if (inject == fault::delivery) {
      entry.settle(outcome::callback_failed);
      stopped = true;
      return;
    }
    entry.settle(outcome::success);
    entry.retained.reset();
    while (completed < submitted && history[completed].result == outcome::success) {
      ++completed;
    }
  }
};

struct mock_backend {
  std::array<mock_queue, 2> queues{};

  void lose_device() noexcept {
    for (auto& queue : queues) {
      queue.stopped = true;
      for (std::size_t i = 0; i < queue.submitted; ++i) {
        queue.history[i].settle(outcome::lost);
      }
    }
  }

  // 测试显式提供使用已结束的证据。设备丢失通知本身不提供该证据。
  void confirm_idle() noexcept {
    for (auto& queue : queues) {
      for (auto& entry : queue.history) {
        if (entry.result != outcome::pending) {
          entry.retained.reset();
        }
      }
    }
  }
};

} // namespace granit::gpu::test
