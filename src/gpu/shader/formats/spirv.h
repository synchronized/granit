// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../backend.h"

namespace granit::gpu::detail {
template <> struct shader_format_model<shader_format::spirv> {
  static bool validate_bytes(std::span<const std::byte>) noexcept;
  static bool validate(shader_code) noexcept;
  static caors::result<module_source> copy(shader_code) noexcept;
  static caors::result<module_source> decode(std::span<const std::byte>) noexcept;
};
} // namespace granit::gpu::detail
