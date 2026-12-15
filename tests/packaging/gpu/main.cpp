// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/backend.h>

#if defined(GLM_FORCE_DEPTH_ZERO_TO_ONE) || defined(CAORS_STATIC_DEFINE)
#error "GPU 消费者不应继承 Caors 的私有编译定义"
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
