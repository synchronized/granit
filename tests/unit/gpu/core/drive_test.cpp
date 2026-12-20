// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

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
