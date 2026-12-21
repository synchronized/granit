// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <granit/gpu/surface_source.h>

namespace granit::gpu::detail {
inline bool supports(const surface_caps& caps, swapchain_desc desc) noexcept {
  for (auto color : caps.formats()) {
    if (color.format != desc.color.format || color.space != desc.color.space)
      continue;
    for (auto mode : caps.modes())
      if (mode == desc.mode)
        return true;
  }
  return false;
}
struct caps_builder {
  static surface_caps make(bool rgba, bool bgra, bool mailbox, bool immediate) noexcept {
    return surface_caps(rgba, bgra, mailbox, immediate);
  }
};
struct surface_target {
  surface_source source = surface_source::canvas({});
  // WebGPU 绑定后由原目标持有选择器副本，设备选取期间的快照只借用它。
  std::uint32_t canvas_key{};

  auto win32() const noexcept { return source.win32_; }
  auto xcb() const noexcept { return source.xcb_; }
  auto wayland() const noexcept { return source.wayland_; }
  std::string_view selector() const noexcept { return source.canvas_.selector; }
};
struct presentation {
  unsigned kinds{};
  std::span<const surface_target> targets{};
};
constexpr unsigned bit(surface_kind k) noexcept { return 1u << static_cast<unsigned>(k); }
} // namespace granit::gpu::detail
