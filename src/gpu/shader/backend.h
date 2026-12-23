// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "module_source.h"
#include <caors/base/result.h>

namespace granit::gpu::detail {
struct shader_format_ops {
  shader_format format;
  bool (*validate)(shader_code) noexcept;
  // 只复制已通过本格式 validate 的原生视图。归档解码自行检查输入。
  caors::result<module_source> (*copy)(shader_code) noexcept;
  caors::result<module_source> (*decode)(std::span<const std::byte>) noexcept;
};

template <shader_format Format>
inline constexpr shader_format_ops shader_format_ops_v{
    .format = Format,
    .validate = shader_format_model<Format>::validate,
    .copy = shader_format_model<Format>::copy,
    .decode = shader_format_model<Format>::decode,
};

// CPU 制品库仍可读取非当前设备的阶段。
const shader_format_ops* find_shader_ops(shader_format) noexcept;
} // namespace granit::gpu::detail
