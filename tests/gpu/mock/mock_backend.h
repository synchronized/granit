// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "command/submission.h"
#include "diagnostics/diagnostics.h"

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
  operation_id id{};
  std::optional<backend_error> error;
  command retained;
  outcome result = outcome::pending;
  int notifications = 0;

  void fail(outcome value, backend_failure reason, const caors::logger* logger) noexcept {
    if (result != outcome::pending) {
      return;
    }
    error.emplace(id, reason);
    settle(value);
    error->log_to(logger);
  }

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
  // 测试中两条队列分别使用奇偶操作号。日志入口由测试持有至设备停止。
  operation_id next{1, 1};
  const caors::logger* logger = nullptr;
  std::optional<backend_error> rejection;

  submission_result submit(command& cmd, fault inject = fault::none) noexcept {
    rejection.reset();
    if (stopped || submitted == history.size() || !cmd || !*cmd) {
      return {admission::rejected, false};
    }
    auto& entry = history[submitted];
    const auto check =
        inject == fault::reserve ? submission_check::invalid : submission_check::ready;
    auto result = submit_once(check, cmd, entry.retained, [&](const auto&) noexcept {
      entry.id = next;
      next.operation += 2;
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
    if (result.update() == queue_update::rollback && check == submission_check::ready) {
      rejection.emplace(entry.id, backend_failure::rejected);
      rejection->log_to(logger);
    } else if (result.update() == queue_update::quarantine) {
      // 未发布序号的记录仍占据预留槽，直到故障清理取得安全证据。
      stopped = true;
      entry.fail(outcome::unknown, backend_failure::admission_unknown, logger);
    } else if (result.update() == queue_update::schedule) {
      ++submitted;
      if (inject == fault::registration) {
        stopped = true;
        entry.fail(outcome::callback_failed, backend_failure::registration_failed, logger);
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
      stopped = true;
      entry.fail(outcome::callback_failed, backend_failure::delivery_failed, logger);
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

  explicit mock_backend(std::uint64_t device = 1, const caors::logger* logger = nullptr) {
    for (std::size_t i = 0; i < queues.size(); ++i) {
      queues[i].next = {device, i + 1};
      queues[i].logger = logger;
    }
  }

  void lose_device() noexcept {
    for (auto& queue : queues) {
      queue.stopped = true;
      for (std::size_t i = 0; i < queue.submitted; ++i) {
        queue.history[i].fail(outcome::lost, backend_failure::device_lost, queue.logger);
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
