// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "backend.h"

namespace granit::gpu::detail {
using spirv_backend = shader_backend<shader_format::spirv>;

shader_code spirv_backend::decode(std::span<const std::byte> bytes, decode_storage& scratch) {
  if (bytes.size() % 4)
    return {};
  // 文件内容可能未对齐，按小端读取到对齐的字存储。
  auto& words = scratch.words;
  words.clear();
  words.reserve(bytes.size() / 4);
  while (!bytes.empty()) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
      value |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
    words.push_back(value);
    bytes = bytes.subspan(4);
  }
  return shader_code::from_native<shader_format::spirv>(words);
}

// 只检查结构，完整的目标环境验证由离线工具负责。
bool spirv_backend::validate(shader_code shader) noexcept {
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

spirv_backend::shader_backend(shader_code code) {
  auto* first = static_cast<const std::uint32_t*>(code.data());
  words.assign(first, first + code.count());
}

shader_code spirv_backend::view() const noexcept {
  return shader_code::from_native<shader_format::spirv>(words);
}
std::span<const std::byte> spirv_backend::bytes() const noexcept {
  return std::as_bytes(std::span(words));
}
} // namespace granit::gpu::detail
