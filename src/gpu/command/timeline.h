// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "backends/device_backend.h"
#include "command/submission.h"
#include "diagnostics/diagnostics.h"
#include <array>
#include <memory>

namespace granit::gpu::detail {
struct evidence {
  std::optional<caors::errc> outcome;
  bool safe{};
  bool lost{};
  // 原生使用结束和通知上下文解除借用可分别到达。
  bool quiet{true};
};

// 地址从预留到最后一次回调返回保持稳定。析构在宿主线程执行实际释放。
struct download_state {
  readback_data data{};
  bool abandoned{};
  std::size_t pitch{}, size{}, row_bytes{}, block_rows{1};
  caors::errc code{caors::errc::backend_failure};
  void copy(const void*) noexcept;
};
// 宿主线程独占代次管理。录制和提交沿用同一个执行载荷，工作线程不改动计数。
struct frame_slot {
  std::uint64_t incarnation{};
  unsigned submitted{};
  bool open{};
};
struct recorded_work;
struct execution {
  virtual const recorded_work* recorded() const noexcept { return nullptr; }
  std::shared_ptr<frame_slot> frame;
  bool submitted{};
  bool streaming{};
  std::shared_ptr<download_state> output;
  virtual ~execution() {
    if (frame && submitted)
      --frame->submitted;
  }
  virtual void settle(std::optional<completion_point>) noexcept {}
  virtual void admitted() noexcept {}
  virtual submission_evidence start(native_task&) noexcept = 0;
  virtual bool timed_inspect(std::uint64_t, evidence&) noexcept { return false; }
  virtual evidence inspect() noexcept = 0;
  // 安全证明先到时只归还执行载荷，仍保留通知上下文。
  virtual void retire() noexcept = 0;
};
using batch = std::optional<std::unique_ptr<execution>>;
struct receipt {
  submission_result decision{admission::rejected, false};
  std::optional<submission> observer;
  submit_issue issue{};
};

struct timeline {
  static receipt submit(const queue&, batch&) noexcept;
  receipt admit(native_task&, batch&, operation_id) noexcept;
  bool poll(bool failed, execution* inspected = nullptr) noexcept;

  struct slot {
    batch work;
    operation_id operation{};
    bool retired{};
    bool streaming{};
    evidence current{};
    std::optional<submission> result;
    notification* points{};
  };
  static constexpr std::uint32_t maximum_capacity = 32;
  std::array<slot, maximum_capacity> entries{};
  std::uint32_t capacity{maximum_capacity};
  std::uint64_t domain{};
  std::uint64_t issued{};
  std::uint64_t prefix{};
  std::uint64_t gap{};
  bool isolated{};
  bool lost{};
  bool awaiting_safety{};
  bool awaiting_callback{};
};

// M1 用后端最小工作验证真实队列进度，无公共空提交入口。
batch make_probe() noexcept;
} // namespace granit::gpu::detail
