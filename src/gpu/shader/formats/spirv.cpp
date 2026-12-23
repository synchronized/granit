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
bool spirv_backend::validate(shader_code shader) noexcept {
  if (shader.format() != shader_format::spirv || !shader.data())
    return false;
  auto words = std::span(static_cast<const std::uint32_t*>(shader.data()),
                         static_cast<std::size_t>(shader.count()));
  if (words.size() < 5 || words[0] != 0x07230203u || words[1] < 0x10000u || words[1] > 0x10600u ||
      (words[1] & 255u) || !words[3] || words[4])
    return false;
  bool capability = false, memory = false, entry = false, function = false;
  for (auto rest = words.subspan(5); !rest.empty();) {
    const auto n = rest.front() >> 16;
    if (!n || n > rest.size())
      return false;
    switch (rest.front() & 0xffffu) {
    case 17:
      if (n != 2)
        return false;
      capability |= rest[1] == 1;
      break;
    case 14:
      if (n != 3 || memory)
        return false;
      memory = true;
      break;
    case 15:
      if (n < 4 || !rest[2] || rest[2] >= words[3])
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
    rest = rest.subspan(n);
  }
  return capability && memory && entry && !function && words.back() == 0x10038u;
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
    for (auto& word : std::span(dst, count)) {
      word = 0;
      for (unsigned i = 0; i < 4; ++i)
        word |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
      bytes = bytes.subspan(4);
    }
  }
  auto code = shader_code::from_native<shader_format::spirv>({dst, count});
  if (!validate(code))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return module_source(std::move(storage), code);
}
} // namespace granit::gpu::detail
