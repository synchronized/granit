// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifndef GRANIT_GPU_SUBMISSION_H_
#define GRANIT_GPU_SUBMISSION_H_

#include <optional>
#include <type_traits>
#include <utility>

namespace granit::gpu::detail {

// 一次原生调用可证明的最小范围。未入队不保证一次性命令仍可用。
enum class submission_evidence {
  rejected_reusable,
  rejected_consumed,
  accepted,
  indeterminate,
  device_lost,
};

enum class submission_check { unsupported, invalid, ready };

enum class admission {
  unsupported,
  rejected,
  accepted,
  indeterminate,
};

enum class queue_update { rollback, schedule, quarantine };

struct submission_result {
  admission status;
  bool command_consumed;
  bool device_lost{};

  [[nodiscard]] constexpr queue_update update() const noexcept {
    switch (status) {
    case admission::accepted:
      return queue_update::schedule;
    case admission::unsupported:
    case admission::rejected:
      return queue_update::rollback;
    case admission::indeterminate:
      return queue_update::quarantine;
    }
    return queue_update::quarantine;
  }
};

// 调用方独占这两个槽位，传入能力与校验结果，并预留观察记录。后端只借用预留槽中的命令。
// 已接纳或接纳不明时，记录必须存活至后端证明使用结束，不能随观察者取消而销毁。
template <class Record, class Submit>
[[nodiscard]] submission_result submit_once(submission_check check, std::optional<Record>& command,
                                            std::optional<Record>& pending,
                                            Submit&& submit) noexcept {
  static_assert(std::is_nothrow_move_constructible_v<Record>);
  static_assert(std::is_nothrow_invocable_r_v<submission_evidence, Submit, const Record&>);

  if (check == submission_check::unsupported) {
    return {admission::unsupported, false};
  }
  if (check != submission_check::ready || !command || pending) {
    return {admission::rejected, false};
  }

  // 先完成所有权移交，再进入可能接纳工作的调用。返回后无需分配。
  pending.emplace(std::move(*command));
  command.reset();
  const auto evidence = std::forward<Submit>(submit)(std::as_const(*pending));
  switch (evidence) {
  case submission_evidence::rejected_reusable:
    command.emplace(std::move(*pending));
    pending.reset();
    return {admission::rejected, false};
  case submission_evidence::rejected_consumed:
    pending.reset();
    return {admission::rejected, true};
  case submission_evidence::accepted:
    return {admission::accepted, true};
  case submission_evidence::device_lost:
    return {admission::indeterminate, true, true};
  case submission_evidence::indeterminate:
    break;
  }
  return {admission::indeterminate, true};
}

} // namespace granit::gpu::detail

#endif
