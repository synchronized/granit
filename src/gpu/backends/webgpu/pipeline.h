// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "resources.h"

namespace granit::gpu::detail {

template <class T, auto Release> struct binding_allocation final : native_resource {
  T handle{};
  ~binding_allocation() override {
    if (handle)
      Release(handle);
  }
};
using group_layout = binding_allocation<WGPUBindGroupLayout, wgpuBindGroupLayoutRelease>;
using group_object = binding_allocation<WGPUBindGroup, wgpuBindGroupRelease>;
using pipeline_object = binding_allocation<WGPUPipelineLayout, wgpuPipelineLayoutRelease>;

} // namespace granit::gpu::detail
