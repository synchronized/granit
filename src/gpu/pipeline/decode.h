// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader_library.h>
#include <vector>

namespace granit::gpu::detail {
// 返回的代码借用输入及临时字存储，反射已复制。
caors::result<shader_artifact> decode_stage(encoded_shader shader,
                                            std::vector<std::uint32_t>& words);
}
