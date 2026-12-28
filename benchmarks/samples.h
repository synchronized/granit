// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace granit_bench {
using clock_type = std::chrono::steady_clock;
constexpr unsigned warmup = 8, count = 101;
#define VERIFY(expr)                                                                               \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "benchmark failed at %d: %s\n", __LINE__, #expr);                       \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

// 保留采集顺序，在计时区间外按最近秩法计算分位数。
struct samples {
  std::array<long long, count> values{};
  void add(unsigned i, clock_type::time_point start, clock_type::time_point end) {
    if (i >= warmup)
      values[i - warmup] =
          std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
  }
  void report(const char* phase, unsigned bytes = 0) const {
    auto ordered = values;
    std::ranges::sort(ordered);
    auto percentile = [&](unsigned p) {
      return static_cast<double>(ordered[(count * p + 99) / 100 - 1]) / 1000.0;
    };
    const auto median = percentile(50);
    std::printf("%s n=%u p50_us=%.3f p95_us=%.3f p99_us=%.3f", phase, count, median, percentile(95),
                percentile(99));
    if (bytes) {
      VERIFY(median > 0);
      std::printf(" payload=%u MiB_s=%.2f", bytes, bytes * 1e6 / (1048576 * median));
    }
    std::printf(" warmup=%u samples_ns=", warmup);
    for (unsigned i = 0; i < count; ++i)
      std::printf("%s%lld", i ? "," : "", values[i]);
    std::puts("");
  }
};
} // namespace granit_bench
