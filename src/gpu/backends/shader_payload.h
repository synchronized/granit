// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/artifact.h>
#include <span>
#include <vector>

namespace granit::gpu::detail {
// 文件输入可能未对齐。需要转换时由调用方保持临时存储至制品库完成复制。
shader_code decode_payload(shader_format format, std::span<const std::byte> bytes,
                           std::vector<std::uint32_t>& words);
} // namespace granit::gpu::detail
