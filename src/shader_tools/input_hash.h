// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <caors/base/sha256.h>
#include <granit/gpu/shader/stage.h>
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
  // 既有缓存按 0、1、2 编码阶段，与 GPU 可见性位和 GRSH 文件编号无关。
  bool stage(gpu::shader_stage value) {
    switch (value) {
    case gpu::shader_stage::vertex:
      return number(0);
    case gpu::shader_stage::fragment:
      return number(1);
    case gpu::shader_stage::compute:
      return number(2);
    }
    return false;
  }
  bool text(std::string_view value) {
    return number(value.size()) && hash.update(std::as_bytes(std::span(value))).ok();
  }
};
}
