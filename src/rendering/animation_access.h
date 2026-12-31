// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/skin.h>

namespace granit::rendering::detail {
struct animation_access {
  static bool compatible(const mesh&) noexcept;
  static mesh attach(const mesh&, const geometry&);
  static geometry attach(const geometry&, std::uint32_t frames, joint_palette, bool tangents);
  static const joint_palette& binding(const geometry&) noexcept;
  static bool tangents(const geometry&) noexcept;
};
} // namespace granit::rendering::detail
