// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "backend.h"

namespace granit::gpu::detail {
using wgsl_backend = shader_backend<shader_format::wgsl>;
shader_code wgsl_backend::decode(std::span<const std::byte> bytes, decode_storage&) {
  return shader_code::from_native<shader_format::wgsl>(
      {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}

bool wgsl_backend::validate(shader_code shader) noexcept {
  std::string_view source(static_cast<const char*>(shader.data()),
                          static_cast<std::size_t>(shader.count()));
  return source.find(char{}) == source.npos;
}

wgsl_backend::shader_backend(shader_code code)
    : text(caors::shared_byte_buffer::copy(
          {static_cast<const std::byte*>(code.data()), static_cast<std::size_t>(code.count())})) {}

shader_code wgsl_backend::view() const noexcept {
  const auto raw = bytes();
  return shader_code::from_native<shader_format::wgsl>(
      {reinterpret_cast<const char*>(raw.data()), raw.size()});
}
std::span<const std::byte> wgsl_backend::bytes() const noexcept { return text.view(); }
} // namespace granit::gpu::detail
