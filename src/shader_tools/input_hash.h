// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <caors/base/sha256.h>
#include <span>
#include <string_view>
namespace granit::shader_tools::detail {
struct input_hash {
  caors::sha256_hasher hash;
  // 长度前缀和数值均按小端 64 位编码，不依赖宿主字长或对象布局。
  bool number(std::uint64_t value) {
    std::array<std::byte, 8> bytes{};
    for (auto& b : bytes) {
      b = static_cast<std::byte>(value & 255);
      value >>= 8;
    }
    return hash.update(bytes).ok();
  }
  bool text(std::string_view value) {
    return number(value.size()) && hash.update(std::as_bytes(std::span(value))).ok();
  }
};
}
