// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/background/module_service.h>

namespace viewer_decoder {
namespace bg = caors::background;
struct shape {
  std::uint32_t width, height;
  bool valid() const noexcept { return width && height && width <= 8192 && height <= 8192; }
  std::size_t size() const noexcept { return std::size_t(width) * height * 4; }
};
inline constexpr auto max_output = 8192u * 8192u * 4u + sizeof(shape);
inline constexpr bg::owned_operation_spec decode{"decode", 512u << 20, max_output};
#if !CAORS_PLATFORM_WEB
inline constexpr bg::owned_operation_spec file{"file", 32768, max_output};
struct module final : bg::compute_module<"viewer_decoder", decode, file> {
#else
struct module final : bg::compute_module<"viewer_decoder", decode> {
#endif
  static const bindings implementations;
};
} // namespace viewer_decoder
