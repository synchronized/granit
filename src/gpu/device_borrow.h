// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/device.h>

namespace granit::gpu::detail {
// 仅在一次同步推进内使用原队列的设备状态。退出时先释放链接，避免触发所有者的关闭。
struct device_borrow final {
private:
  device view_;

public:
  explicit device_borrow(const queue& q) noexcept : view_(q.link_) {}
  device_borrow(const device_borrow&) = delete;
  ~device_borrow() { view_.link_ = link{}; }
  const device& get() const& noexcept { return view_; }
};
} // namespace granit::gpu::detail
