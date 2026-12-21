// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "shader_payload.h"
#include "../../formats/shader/codec.h"
#include "../../formats/shader/shader_access.h"
#include "pipeline/bindings.h"
#include <algorithm>
#include <functional>

namespace granit::gpu::detail {
// 离线制品库允许同名双目标，两个结构检查器均不调用原生 SDK。
shader_code decode_payload(std::uint32_t format, std::span<const std::byte> bytes,
                           std::vector<std::uint32_t>& words) {
  namespace wire = granit::detail::shader_codec;
  if (format == wire::wgsl)
    return shader_access::wgsl({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
  if (format != wire::spirv || bytes.size() % 4)
    return {};
  words.reserve(bytes.size() / 4);
  while (!bytes.empty()) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
      value |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
    words.push_back(value);
    bytes = bytes.subspan(4);
  }
  return shader_access::validated_spirv(words);
}

// 制品须预先通过目标环境验证。这里拦截截断、错误封装和缺失必要指令。
bool valid_module(shader_code shader) noexcept {
  if (!shader.count() || !shader.data())
    return false;
  if (shader.format() == shader_format::wgsl) {
    std::string_view text(static_cast<const char*>(shader.data()),
                          static_cast<std::size_t>(shader.count()));
    return text.find(char{}) == text.npos;
  }
  if (shader.format() != shader_format::spirv)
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
module_source::module_source(shader_code code) {
  auto count = static_cast<std::size_t>(code.count());
  if (code.format() == shader_format::spirv) {
    auto* first = static_cast<const std::uint32_t*>(code.data());
    words.assign(first, first + count);
    count *= sizeof(std::uint32_t);
  } else {
    text = caors::shared_byte_buffer::copy({static_cast<const std::byte*>(code.data()), count});
  }
  hash = std::hash<std::string_view>{}({static_cast<const char*>(code.data()), count});
}

bool module_source::operator==(const module_source& other) const noexcept {
  return hash == other.hash && words == other.words &&
         std::ranges::equal(text.view(), other.text.view());
}

shader_code module_source::view() const noexcept {
  if (!words.empty())
    return shader_access::validated_spirv(words);
  auto bytes = text.view();
  return shader_access::wgsl({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
}
} // namespace granit::gpu::detail
