// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/platform/detection.h>
#include <granit/gpu/format.h>

static_assert(granit::gpu::vertex_format_size(granit::gpu::vertex_format::float3) == 12);
static_assert(granit::gpu::index_format_size(granit::gpu::index_format::uint16) == 2);
static_assert(granit::gpu::texture_format_size(granit::gpu::texture_format::rgba16_float) == 8);

#include <granit/gpu/backend.h>
#include <granit/gpu/shader/artifact.h>

#if defined(CAORS_PROFILE_TRACY) || defined(CAORS_PROFILE_DETAILED) || defined(TRACY_ENABLE)
#error "仅链接 GPU 的消费者不得继承性能分析宏"
#endif

#if defined(GLM_FORCE_DEPTH_ZERO_TO_ONE) ||                                                        \
    defined(CAORS_STATIC_DEFINE) != defined(EXPECT_STATIC_CAORS)
#error "GPU 消费者的 Caors 链接宏或数学配置不符合公开依赖"
#endif

#if defined(GRANIT_GPU_TARGET_OS) || defined(GRANIT_GPU_FRONTEND)
#error "GPU 私有探测结果不得传播给使用方"
#endif

#if defined(VK_VERSION_1_0) || defined(WGPU_EXPORT)
#error "GPU 后端头文件不得传递给用户"
#endif

namespace {
using granit::gpu::shader_code;
using granit::gpu::shader_format;

template <shader_format target, class T>
concept native_input = requires(T value) { shader_code::from_native<target>(value); };

using words = std::span<const std::uint32_t>;
static_assert(native_input<shader_format::spirv, words>);
static_assert(native_input<shader_format::wgsl, std::string_view>);
static_assert(!native_input<shader_format::wgsl, words>);
static_assert(!native_input<shader_format::spirv, std::string_view>);
static_assert(!native_input<shader_format::spirv, std::span<const std::byte>>);
static_assert(!native_input<shader_format::invalid, std::string_view>);
static_assert(!native_input<static_cast<shader_format>(42), words>);
static_assert(shader_code::from_native<shader_format::spirv>({}).count() == 0);
static_assert(shader_code::from_native<shader_format::wgsl>({}).format() == shader_format::wgsl);
}

int main() {
#if CAORS_PLATFORM_WEB
  constexpr auto expected = granit::gpu::backend::webgpu;
#else
  constexpr auto expected = granit::gpu::backend::vulkan;
#endif
  return granit::gpu::compiled_backend() == expected && granit::gpu::runtime_version_matches() ? 0
                                                                                               : 1;
}
