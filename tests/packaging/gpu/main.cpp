// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/backend.h>

#if defined(VK_VERSION_1_0) || defined(WGPU_EXPORT)
#error "GPU 后端头文件不得传递给用户"
#endif

int main() {
#ifdef __EMSCRIPTEN__
  constexpr auto expected = granit::gpu::backend::webgpu;
#else
  constexpr auto expected = granit::gpu::backend::vulkan;
#endif
  return granit::gpu::compiled_backend() == expected ? 0 : 1;
}
