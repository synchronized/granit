// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/backend.h>

#include <vulkan/vulkan_core.h>

static_assert(VK_HEADER_VERSION == 350);

namespace granit::gpu {

backend compiled_backend() noexcept { return backend::vulkan; }

} // namespace granit::gpu
