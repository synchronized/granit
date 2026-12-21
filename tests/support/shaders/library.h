// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <granit/gpu/shader_library.h>
#include <utility>
#include <vector>

namespace portable {
namespace gpu = granit::gpu;

inline gpu::shader_library load(const char* path) {
  auto fail = [path] {
    std::fprintf(stderr, "无法读取或解码测试着色器程序库 %s\n", path);
    std::abort();
  };
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  const std::streamoff size = input.tellg();
  if (size <= 0)
    fail();
  std::vector<std::byte> bytes(static_cast<std::size_t>(size));
  if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size))
    fail();
  auto lib = gpu::shader_library::load_archive(bytes);
  if (lib.failed())
    fail();
  return std::move(lib).value();
}

inline gpu::shader_library load_fixtures() { return load(GRANIT_TEST_SHADER_DIR "/test.grshlib"); }

inline const gpu::shader_library& fixtures() {
  static const auto lib = load_fixtures();
  return lib;
}

inline const gpu::shader_library& standard() {
  static const auto lib = load(GRANIT_TEST_SHADER_DIR "/standard.grshlib");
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
