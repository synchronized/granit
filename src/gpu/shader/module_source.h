// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/memory/memory_block.h>
#include <granit/gpu/shader/artifact.h>

namespace granit::gpu::detail {
template <shader_format> struct shader_format_model;

// 只移动分配句柄，代码视图始终引用同一块不可变存储。
class module_source {
public:
  shader_code view() const noexcept { return storage_ ? code_ : shader_code{}; }
  bool matches(shader_code other) const noexcept;
  std::size_t hash;
  bool operator==(const module_source&) const noexcept;

private:
  template <shader_format> friend struct shader_format_model;
  module_source(caors::memory_block storage, shader_code code) noexcept;
  caors::memory_block storage_;
  shader_code code_;
};
} // namespace granit::gpu::detail
