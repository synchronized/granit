// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "backend.h"
#include <granit/gpu/shader_library.h>

namespace granit::gpu::detail {
// 输入为已校验并去掉摘要的 GRSH 正文。返回的代码借用输入及临时存储，反射已复制。
caors::result<shader_artifact> decode_stage_body(encoded_shader shader, decode_storage& scratch);
}
