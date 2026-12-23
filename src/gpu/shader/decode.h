// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "backend.h"
#include <granit/gpu/shader_library.h>
#include <optional>

namespace granit::gpu::detail {
struct decoded_stage {
  shader_format format;
  std::optional<module_source> source;
  shader_reflection reflection;
};

// 输入为已校验并去掉摘要的 GRSH 正文。合法异端阶段只返回格式，不保留代码和反射。
caors::result<decoded_stage> decode_stage_body(std::span<const std::byte> body);
}
