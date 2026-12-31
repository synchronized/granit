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
  static bool buffer_idle(const device& d, buffer_ref buffer) noexcept {
    return d.link_.buffer_idle(buffer);
  }
  static bool texture_idle(const device& d, texture_ref texture) noexcept {
    return d.link_.texture_idle(texture);
  }
  static bool group_idle(const device& d, bind_group_ref group) noexcept {
    return d.link_.group_idle(group);
  }
  const device& get() const& noexcept { return view_; }
};
} // namespace granit::gpu::detail
