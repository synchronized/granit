// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <caors/platform/detection.h>
#include <chrono>
#include <thread>

namespace granit::test {
// tick 只在完成时返回 true。允许立即完成，截止后禁止继续发起新一轮推进。
template <class Tick, class Now, class Pause>
bool drive_until(Tick tick, Now now, Pause pause, decltype(now()) deadline) {
  for (;;) {
    if (tick())
      return true;
    if (now() >= deadline)
      return false;
    pause();
    if (now() >= deadline)
      return false;
  }
}

#if !CAORS_PLATFORM_WEB
template <class Tick> bool drive(Tick tick, std::chrono::seconds budget) {
  using clock = std::chrono::steady_clock;
  return drive_until(tick, clock::now, std::this_thread::yield, clock::now() + budget);
}
#endif
} // namespace granit::test
