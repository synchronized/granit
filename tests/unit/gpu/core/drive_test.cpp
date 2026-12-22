// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../backends/common/lifecycle_timeout.h"
#include "../../../support/drive.h"
#include <catch2/catch_test_macros.hpp>

TEST_CASE("受控推进按完成条件退出且不会在截止后继续调用", "[lifecycle]") {
  unsigned time = 0;
  unsigned ticks = 0;
  auto run = [&](unsigned ready) {
    return granit::test::drive_until([&] { return ++ticks == ready; }, [&] { return time; },
                                     [&] { ++time; }, 3u);
  };
  SECTION("立即完成") {
    CHECK(run(1));
    CHECK(time == 0);
  }
  SECTION("延迟完成") {
    CHECK(run(3));
    CHECK(time == 2);
  }
  SECTION("永不完成") {
    CHECK_FALSE(run(0));
    CHECK(time == 3);
    CHECK(ticks == 3);
  }
}

TEST_CASE("超时区分刚进入阶段和阶段内等待", "[lifecycle]") {
  using namespace std::chrono_literals;
  granit::test::lifecycle_progress progress{};
  auto time = progress.start;
  auto now = [&] { return time; };
  SECTION("切换后截止，尚未推进新阶段") {
    auto tick = [&] {
      time += 35s;
      progress.observe(22, 24, now);
      return false;
    };
    CHECK_FALSE(granit::test::drive_until(tick, now, [] {}, progress.start + 35s));
    CHECK(progress.previous == 22);
    CHECK(progress.timing(time) == "elapsed_ms=35000 phase_ms=0 ticks=1 phase_ticks=0");
  }
  SECTION("阶段内重复推进不重置计时") {
    progress.observe(0, 17, now);
    time += 1s;
    progress.observe(17, 18, now);
    auto tick = [&] {
      progress.observe(18, 18, now);
      return false;
    };
    CHECK_FALSE(granit::test::drive_until(tick, now, [&] { time += 17s; }, progress.start + 35s));
    CHECK(progress.previous == 17);
    CHECK(progress.timing(time) == "elapsed_ms=35000 phase_ms=34000 ticks=4 phase_ticks=2");
  }
}

TEST_CASE("关闭没有首错时仍报告阻塞和排空状态", "[lifecycle]") {
  using granit::gpu::close_blocker;
  using granit::test::close_summary;
  CHECK(close_summary({false, caors::errc::success, close_blocker::safety}) ==
        "blocked_on=safety drained=false");
  CHECK(close_summary({true, caors::errc::success, close_blocker::none}) ==
        "blocked_on=none drained=true");
}
