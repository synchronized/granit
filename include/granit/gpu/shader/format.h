// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdint>

namespace granit::gpu {
/** 编译制品格式。枚举值不作为 GRSH 文件编号。 */
enum class shader_format : std::uint8_t { spirv = 0, wgsl = 1, invalid = 255 };
} // namespace granit::gpu
