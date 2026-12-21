// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "resources.h"
#include <spirv_reflect.h>

namespace granit::gpu::detail {
struct module_allocation final : native_resource {
  native_task& task;
  VkShaderModule handle{};
  SpvReflectShaderModule reflection{};
  bool reflected{};
  explicit module_allocation(native_task& owner) : task(owner) {}
  ~module_allocation() override;
};
} // namespace granit::gpu::detail
