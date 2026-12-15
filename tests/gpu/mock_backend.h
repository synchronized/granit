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

enum class outcome { pending, success, lost };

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

  submission_result submit(command& cmd) noexcept {
    if (stopped || submitted == history.size() || !cmd || !*cmd) {
      return {admission::rejected, false};
    }
    auto& entry = history[submitted];
    auto result = submit_once(submission_check::ready, cmd, entry.retained,
                              [](const auto&) noexcept { return submission_evidence::accepted; });
    if (result.update() == queue_update::schedule) {
      ++submitted;
    }
    return result;
  }

  void complete(std::size_t serial) noexcept {
    if (!serial || serial > submitted) {
      return;
    }
    auto& entry = history[serial - 1];
    if (entry.result != outcome::pending) {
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
