// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "wgsl.h"
#include <cstring>
#include <new>
#include <utility>

namespace granit::gpu::detail {
using wgsl_backend = shader_format_model<shader_format::wgsl>;

bool wgsl_backend::validate_bytes(std::span<const std::byte> bytes) noexcept {
  return !bytes.empty() && !std::memchr(bytes.data(), 0, bytes.size());
}

bool wgsl_backend::validate(shader_code code) noexcept {
  return code.format() == shader_format::wgsl && code.data() &&
         validate_bytes(
             {static_cast<const std::byte*>(code.data()), static_cast<std::size_t>(code.count())});
}

caors::result<module_source> wgsl_backend::copy(shader_code code) noexcept {
  if (code.format() != shader_format::wgsl || !code.data() || !code.count())
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  auto size = static_cast<std::size_t>(code.count());
  auto storage = caors::try_allocate_block(size, alignof(char));
  if (!storage)
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  auto* dst = ::new (storage.data()) char[size];
  std::memcpy(dst, code.data(), size);
  return module_source(std::move(storage),
                       shader_code::from_native<shader_format::wgsl>({dst, size}));
}

caors::result<module_source> wgsl_backend::decode(std::span<const std::byte> bytes) noexcept {
  if (bytes.empty())
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  auto code = shader_code::from_native<shader_format::wgsl>(
      {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  if (!validate(code))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return copy(code);
}
} // namespace granit::gpu::detail
