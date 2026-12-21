// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "module_source.h"
#include <algorithm>
#include <functional>

namespace granit::gpu::detail {
module_source::module_source(shader_code code) : data(copy(code)) {
  const auto raw = bytes();
  hash = std::hash<std::string_view>{}({reinterpret_cast<const char*>(raw.data()), raw.size()});
}

bool module_source::operator==(const module_source& other) const noexcept {
  return hash == other.hash && data.index() == other.data.index() &&
         std::ranges::equal(bytes(), other.bytes());
}

shader_code module_source::view() const noexcept {
  return std::visit([](const auto& source) { return source.view(); }, data);
}

std::span<const std::byte> module_source::bytes() const noexcept {
  return std::visit([](const auto& source) { return source.bytes(); }, data);
}
} // namespace granit::gpu::detail
