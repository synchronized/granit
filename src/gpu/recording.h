// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "bindings.h"
#include "timeline.h"
#include <atomic>

namespace granit::gpu::detail {
struct transfer_use {
  retained source, target;
  resource_id destination{};
  std::uint64_t offset{}, size{};
};
struct recorded_work : execution {
  std::vector<transfer_use> uses;
  virtual void encode(const transfer_use&, std::uint64_t) noexcept = 0;
  virtual bool finish() noexcept = 0;
  virtual bool quiet() const noexcept { return true; }
};
std::unique_ptr<recorded_work> begin_commands(native_task&) noexcept;

// 宿主持有节点，工作线程只发布归还信号，避免在工作线程释放原生依赖。
struct recording {
  resources* table{};
  std::atomic<bool> stopped{}, returned{};
  batch work;
  recorded_work& commands() noexcept { return static_cast<recorded_work&>(**work); }
};
}
