// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "backend.h"
#include <granit/gpu/shader_library.h>

namespace granit::gpu::detail {
struct decoded_stage {
  module_source source;
  shader_reflection reflection;
};

// 输入为已校验并去掉摘要的 GRSH 正文，返回值独立持有代码与反射。
caors::result<decoded_stage> decode_stage_body(std::span<const std::byte> body);
}
