// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <chrono>
#include <granit/gpu/device.h>
#include <iterator>
#include <string>

namespace granit::test {
struct lifecycle_progress {
  using clock = std::chrono::steady_clock;
  clock::time_point start;
  clock::time_point entered = start;
  unsigned long long ticks{}, phase_ticks{};
  int previous = -1;

  // 触发切换的调用计入旧阶段。截止时新阶段可能一次也未推进。
  template <class Now> void observe(int before, int after, Now now) {
    ++ticks;
    ++phase_ticks;
    if (before != after) {
      previous = before;
      entered = now();
      phase_ticks = 0;
    }
  }

  std::string timing(clock::time_point end) const {
    using namespace std::chrono;
    return "elapsed_ms=" + std::to_string(duration_cast<milliseconds>(end - start).count()) +
           " phase_ms=" + std::to_string(duration_cast<milliseconds>(end - entered).count()) +
           " ticks=" + std::to_string(ticks) + " phase_ticks=" + std::to_string(phase_ticks);
  }
};

// 正常关闭尚未排空时没有首错，format_fault 会返回空串，仍需单独记录阻塞原因。
inline std::string close_summary(gpu::close_progress status) {
  constexpr const char* blockers[] = {"none",      "initialization", "callback",
                                      "execution", "cleanup",        "safety",
                                      "recording", "frame_lease",    "mapping_lease"};
  static_assert(std::size(blockers) == unsigned(gpu::close_blocker::mapping_lease) + 1);
  const auto index = unsigned(status.blocked_on());
  std::string text = "blocked_on=";
  text += index < std::size(blockers) ? blockers[index] : "unknown";
  text += status.drained() ? " drained=true" : " drained=false";
  return text;
}
} // namespace granit::test
