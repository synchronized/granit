// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifndef GRANIT_GPU_BACKEND_H_
#define GRANIT_GPU_BACKEND_H_

#include <cstdint>

#include <granit/gpu/export.h>

namespace granit::gpu {

/** 当前构建采用的图形后端。 */
enum class backend : std::uint8_t { vulkan, webgpu };

/** 返回库编译时选择的后端。可并发调用，不创建设备，也不探测运行时可用性。 */
[[nodiscard]] GRANIT_GPU_API backend compiled_backend() noexcept;

/** 检查当前加载的 Caors 运行库与构建头的版本是否相同。可并发调用，不保证 ABI 兼容。 */
[[nodiscard]] GRANIT_GPU_API bool runtime_version_matches() noexcept;

} // namespace granit::gpu

#endif
