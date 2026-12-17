// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/backend.h>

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

int main() {
#ifdef __EMSCRIPTEN__
  constexpr auto expected = granit::gpu::backend::webgpu;
#else
  constexpr auto expected = granit::gpu::backend::vulkan;
#endif
  return granit::gpu::compiled_backend() == expected && granit::gpu::runtime_version_matches() ? 0
                                                                                               : 1;
}
