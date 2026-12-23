// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstddef>
#include <granit/gpu/shader/format.h>
#include <span>
#include <string_view>

namespace granit::gpu {
/** 完整分块输入。目录、视图列表及各块均借用至调用返回。 */
struct shader_library_parts {
  std::span<const std::byte> directory;
  std::span<const std::span<const std::byte>> payloads;
};

/** portable 程序的精确查询键。selection 是离线投影与入口实参的规范字节，无选择时为空。 */
struct shader_program_key {
  std::string_view shader, program;
  shader_format format = shader_format::invalid;
  std::span<const std::byte> selection{};
};
} // namespace granit::gpu
