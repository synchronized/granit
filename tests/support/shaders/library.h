// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#ifdef GRANIT_TEST_PORTABLE_HEADER
#include GRANIT_TEST_PORTABLE_HEADER
#else
#include "portable.h"
#endif
#include <cstdlib>
#include <granit/gpu/shader_library.h>

namespace portable {
namespace gpu = granit::gpu;

inline gpu::shader_library load_fixtures() {
  return gpu::shader_library::load_archive(std::as_bytes(std::span(data::fixtures))).value();
}

inline const gpu::shader_library& fixtures() {
  static const auto lib = load_fixtures();
  return lib;
}

inline const gpu::shader_library& standard() {
  static const auto lib =
      gpu::shader_library::load_archive(std::as_bytes(std::span(data::standard))).value();
  return lib;
}

inline gpu::shader_program program(std::string_view name,
                                   gpu::shader_format format = gpu::target_shader_format()) {
  auto result = fixtures().find_program({"test", name, format});
  if (!result)
    std::abort();
  return result;
}

// 仅供独立阶段组合和自定义反射测试。返回值借用进程内不可变库。
inline const gpu::shader_artifact&
artifact(std::string_view name, gpu::shader_format format = gpu::target_shader_format()) {
  if (auto* item = fixtures().find(name, format))
    return *item;
  if (auto* item = standard().find(name, format))
    return *item;
  std::abort();
}
} // namespace portable
