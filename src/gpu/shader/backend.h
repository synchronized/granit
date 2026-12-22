// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <caors/core/byte_buffer.h>
#include <granit/gpu/shader/artifact.h>

namespace granit::gpu::detail {
struct decode_storage {
  caors::vector<std::uint32_t> words;
};

template <shader_format> struct shader_backend;

template <> struct shader_backend<shader_format::spirv> {
  static shader_code decode(std::span<const std::byte>, decode_storage&);
  static bool validate(shader_code) noexcept;

  explicit shader_backend(shader_code);
  shader_code view() const noexcept;
  std::span<const std::byte> bytes() const noexcept;

private:
  caors::vector<std::uint32_t> words;
};

template <> struct shader_backend<shader_format::wgsl> {
  static shader_code decode(std::span<const std::byte>, decode_storage&);
  static bool validate(shader_code) noexcept;

  explicit shader_backend(shader_code);
  shader_code view() const noexcept;
  std::span<const std::byte> bytes() const noexcept;

private:
  caors::shared_byte_buffer text;
};

// 载荷视图借用输入或临时存储，直到制品库复制完成。
shader_code decode_payload(shader_format, std::span<const std::byte>, decode_storage&);
bool valid_module(shader_code) noexcept;
} // namespace granit::gpu::detail
