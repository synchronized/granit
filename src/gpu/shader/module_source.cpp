// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "module_source.h"
#include <cstring>
#include <functional>
#include <utility>

namespace granit::gpu::detail {
module_source::module_source(caors::memory_block storage, shader_code code) noexcept
    : hash(std::hash<std::string_view>{}(
          {static_cast<const char*>(storage.data()), storage.size()})),
      storage_(std::move(storage)), code_(code) {}

bool module_source::matches(shader_code other) const noexcept {
  return storage_ && other.data() && other.format() == code_.format() &&
         other.count() == code_.count() &&
         std::memcmp(storage_.data(), other.data(), storage_.size()) == 0;
}

bool module_source::operator==(const module_source& other) const noexcept {
  return hash == other.hash && view().format() == other.view().format() &&
         storage_.size() == other.storage_.size() &&
         (!storage_ || std::memcmp(storage_.data(), other.storage_.data(), storage_.size()) == 0);
}
} // namespace granit::gpu::detail
