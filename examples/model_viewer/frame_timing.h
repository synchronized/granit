// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>

namespace viewer {
// 只在成功输出画面时采样，按实际经过时间求平均，避免把异步推进次数算进帧率。
struct frame_rate {
  double fps{};

  void presented(std::uint64_t now_ms) {
    if (!started) {
      started = true;
      start = now_ms;
      return;
    }
    ++frames;
    const auto elapsed = now_ms - start;
    if (elapsed >= 500) {
      fps = 1000.0 * frames / double(elapsed);
      start = now_ms;
      frames = 0;
    }
  }

private:
  bool started{};
  std::uint64_t start{};
  unsigned frames{};
};

// 时间按相邻两次呈现划分。协程挂起期间仍可能有设备推进，单独累计宿主回调外的间隔。
struct frame_timing {
  enum phase { between, ui, forward, graph, resources, present, count };
  bool enabled{};

  void resume() {
    if (!enabled || !started)
      return;
    auto now = timestamp();
    gaps[current] += now - last;
    last = now;
    ++ticks;
  }
  void pause(bool waiting) {
    if (enabled && started && waiting)
      ++idle;
    enter(current);
  }
  void enter(phase next) {
    if (!enabled || !started)
      return;
    auto now = timestamp();
    active[current] += now - last;
    last = now;
    current = next;
  }
  void finish() {
    if (!enabled)
      return;
    if (started) {
      enter(between);
      std::printf("cpu-frame %u", ticks);
      for (unsigned i = 0; i < count; ++i)
        std::printf(" %llu %llu", static_cast<unsigned long long>(active[i]),
                    static_cast<unsigned long long>(gaps[i]));
      std::printf(" %u\n", idle);
    }
    active = {};
    gaps = {};
    ticks = idle = 0;
    started = true;
    last = timestamp();
  }

private:
  static std::uint64_t timestamp() {
    using namespace std::chrono;
    return static_cast<std::uint64_t>(
        duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
  }
  bool started{};
  phase current = between;
  unsigned ticks{}, idle{};
  std::uint64_t last{};
  std::array<std::uint64_t, count> active{}, gaps{};
};
} // namespace viewer
