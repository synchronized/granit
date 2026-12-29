// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../common/application.h"

namespace viewer::tests {
// 同一探针可由桌面循环和浏览器帧回调驱动。
struct progress {
  struct expected_failure {};
  granit::gpu::instance root = granit::gpu::create_instance().value();
  unsigned step = 0, drains = 0;
  granit_examples::application app{root, run()};

  caors::task<void> run() {
    auto device = co_await root.request_device();
    if (!device)
      throw std::runtime_error("open device failed");
    ++step;
    co_await granit_examples::next_tick();
    ++step;
    throw expected_failure{};
  }

  bool tick() {
    auto before = step;
    try {
      // 模拟独立后台服务需要多轮排空，任务异常也必须等两侧完成才交付。
      if (app.tick([&] { return ++drains >= 3; }) || step > before + 1)
        throw std::runtime_error("unexpected viewer progress");
      if (app.waiting() && (step != before || drains != 0))
        throw std::runtime_error("viewer reported idle during work or shutdown");
    } catch (const expected_failure&) {
      if (before < 1 || step != 2 || drains < 3 || !root.close_status().drained())
        throw std::runtime_error("viewer failed before drain");
      return true;
    }
    return false;
  }
};
} // namespace viewer::tests
