// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <granit/gpu/device.h>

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
  surface_kind kind{};
  void* host{};
  void* window{};
  std::uint32_t id{};
};
struct presentation {
  unsigned kinds{};
  std::span<const surface_target> targets{};
};
constexpr unsigned bit(surface_kind k) noexcept { return 1u << static_cast<unsigned>(k); }
} // namespace granit::gpu::detail
