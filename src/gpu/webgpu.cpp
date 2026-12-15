// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/backend.h>

#include <webgpu/webgpu.h>

namespace granit::gpu {

backend compiled_backend() noexcept { return backend::webgpu; }

} // namespace granit::gpu
