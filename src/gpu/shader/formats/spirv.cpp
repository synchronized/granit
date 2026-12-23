// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "spirv.h"
#include <bit>
#include <cstring>
#include <new>
#include <utility>

namespace granit::gpu::detail {
using spirv_backend = shader_format_model<shader_format::spirv>;

// 只检查结构，完整的目标环境验证由离线工具负责。
namespace {
bool valid_words(std::size_t size, auto word) noexcept {
  if (size < 5 || word(0) != 0x07230203u || word(1) < 0x10000u || word(1) > 0x10600u ||
      (word(1) & 255u) || !word(3) || word(4))
    return false;
  bool capability = false, memory = false, entry = false, function = false;
  for (std::size_t pos = 5; pos < size;) {
    const auto n = word(pos) >> 16;
    if (!n || n > size - pos)
      return false;
    switch (word(pos) & 0xffffu) {
    case 17:
      if (n != 2)
        return false;
      capability |= word(pos + 1) == 1;
      break;
    case 14:
      if (n != 3 || memory)
        return false;
      memory = true;
      break;
    case 15:
      if (n < 4 || !word(pos + 2) || word(pos + 2) >= word(3))
        return false;
      entry = true;
      break;
    case 54:
      if (n != 5 || function)
        return false;
      function = true;
      break;
    case 56:
      if (n != 1 || !function)
        return false;
      function = false;
      break;
    }
    pos += n;
  }
  return capability && memory && entry && !function && word(size - 1) == 0x10038u;
}

// 非当前目标也检查指令结构，无需为未对齐的归档另分配模块。
std::uint32_t read_word(std::span<const std::byte> bytes, std::size_t index) noexcept {
  std::uint32_t value = 0;
  for (unsigned i = 0; i < 4; ++i)
    value |= std::to_integer<std::uint32_t>(bytes[4 * index + i]) << (8 * i);
  return value;
}
}

bool spirv_backend::validate_bytes(std::span<const std::byte> bytes) noexcept {
  return bytes.size() % 4 == 0 &&
         valid_words(bytes.size() / 4, [&](std::size_t i) { return read_word(bytes, i); });
}

bool spirv_backend::validate(shader_code shader) noexcept {
  if (shader.format() != shader_format::spirv || !shader.data())
    return false;
  auto words = std::span(static_cast<const std::uint32_t*>(shader.data()),
                         static_cast<std::size_t>(shader.count()));
  return valid_words(words.size(), [&](std::size_t i) { return words[i]; });
}

caors::result<module_source> spirv_backend::copy(shader_code code) noexcept {
  if (code.format() != shader_format::spirv || !code.data() || !code.count())
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  auto words = std::span(static_cast<const std::uint32_t*>(code.data()),
                         static_cast<std::size_t>(code.count()));
  auto storage = caors::try_allocate_block(words.size_bytes(), alignof(std::uint32_t));
  if (!storage)
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  auto* dst = ::new (storage.data()) std::uint32_t[words.size()];
  std::memcpy(dst, words.data(), words.size_bytes());
  return module_source(std::move(storage),
                       shader_code::from_native<shader_format::spirv>({dst, words.size()}));
}

caors::result<module_source> spirv_backend::decode(std::span<const std::byte> bytes) noexcept {
  if (bytes.empty() || bytes.size() % 4)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  auto storage = caors::try_allocate_block(bytes.size(), alignof(std::uint32_t));
  if (!storage)
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  // 归档可能未对齐。直接在最终存储中建立字数组，并按小端读取。
  auto count = bytes.size() / 4;
  auto* dst = ::new (storage.data()) std::uint32_t[count];
  if constexpr (std::endian::native == std::endian::little) {
    std::memcpy(dst, bytes.data(), bytes.size());
  } else {
    for (std::size_t i = 0; i < count; ++i)
      dst[i] = read_word(bytes, i);
  }
  auto code = shader_code::from_native<shader_format::spirv>({dst, count});
  if (!validate(code))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return module_source(std::move(storage), code);
}
} // namespace granit::gpu::detail
