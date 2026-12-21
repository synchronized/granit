// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "resources.h"

namespace granit::gpu::detail {
struct module_allocation final : native_resource {
  WGPUShaderModule handle{};
  ~module_allocation() override;
};
} // namespace granit::gpu::detail
