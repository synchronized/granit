// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "backend.h"
#include "formats/spirv.h"
#include "formats/wgsl.h"

namespace granit::gpu::detail {
const shader_format_ops* find_shader_ops(shader_format format) noexcept {
  static constexpr const shader_format_ops* formats[]{&shader_format_ops_v<shader_format::spirv>,
                                                      &shader_format_ops_v<shader_format::wgsl>};
  for (auto* ops : formats)
    if (ops->format == format)
      return ops;
  return nullptr;
}
} // namespace granit::gpu::detail
