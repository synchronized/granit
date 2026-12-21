// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdint>

namespace granit::detail::shader_codec {
// 单阶段小端格式。编号与宿主和 GPU 的枚举布局独立。末尾为前面所有字节的 SHA-256。
inline constexpr std::uint32_t magic = 0x48535247; // GRSH
inline constexpr std::uint32_t version = 2;
enum constant_type : std::uint32_t { int32 = 1 };
enum format : std::uint32_t { spirv = 1, wgsl };
enum stage : std::uint32_t { vertex = 1, fragment, compute };
enum resource : std::uint32_t { uniform = 1, texture, sampler, storage, read_only };
} // namespace granit::detail::shader_codec
