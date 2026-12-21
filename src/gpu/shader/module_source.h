// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "backend.h"
#include <variant>

namespace granit::gpu::detail {
struct module_source {
  explicit module_source(shader_code);
  shader_code view() const noexcept;
  std::size_t hash{};
  bool operator==(const module_source&) const noexcept;

private:
  using storage =
      std::variant<shader_backend<shader_format::spirv>, shader_backend<shader_format::wgsl>>;
  static storage copy(shader_code);
  storage data;
  std::span<const std::byte> bytes() const noexcept;
};
} // namespace granit::gpu::detail
