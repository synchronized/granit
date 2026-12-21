// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "device.h"

namespace granit::gpu::detail {

struct allocation final : native_resource {
  WGPUBuffer handle{};
  ~allocation() override {
    if (handle)
      wgpuBufferRelease(handle);
  }
};
struct image_allocation final : native_resource {
  WGPUTexture handle{};
  ~image_allocation() override {
    if (handle)
      wgpuTextureRelease(handle);
  }
};
struct view_allocation final : native_resource {
  WGPUTextureView handle{};
  ~view_allocation() override {
    if (handle)
      wgpuTextureViewRelease(handle);
  }
};
struct sampler_allocation final : native_resource {
  WGPUSampler handle{};
  ~sampler_allocation() override {
    if (handle)
      wgpuSamplerRelease(handle);
  }
};
template <class T, class Create>
native_resource* checked_create(native_task& task, T* out, Create create) noexcept {
  // 独立作用域包围一次创建。全部回调返回前不能发布或释放记录。
  wgpuDevicePushErrorScope(task.device, WGPUErrorFilter_Validation);
  wgpuDevicePushErrorScope(task.device, WGPUErrorFilter_OutOfMemory);
  wgpuDevicePushErrorScope(task.device, WGPUErrorFilter_Internal);
  out->handle = create();
  if (!out->handle)
    out->code = caors::errc::backend_failure;
  auto cb = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
  cb.mode = WGPUCallbackMode_AllowProcessEvents;
  cb.userdata1 = out;
  cb.callback = [](WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView, void* data,
                   void*) {
    auto& value = *static_cast<T*>(data);
    if (status != WGPUPopErrorScopeStatus_Success || type != WGPUErrorType_NoError)
      value.code = type == WGPUErrorType_OutOfMemory ? caors::errc::out_of_memory
                                                     : caors::errc::backend_failure;
    --value.pending;
  };
  out->pending = 3;
  for (int i = 0; i < 3; ++i)
    if (!wgpuDevicePopErrorScope(task.device, cb).id) {
      --out->pending;
      out->code = caors::errc::backend_failure;
    }
  return out;
}
inline WGPUTextureFormat color_format(texture_format format) noexcept {
  switch (format) {
  case texture_format::rgba8_unorm:
    return WGPUTextureFormat_RGBA8Unorm;
  case texture_format::bgra8_unorm:
    return WGPUTextureFormat_BGRA8Unorm;
  case texture_format::rgba16_float:
    return WGPUTextureFormat_RGBA16Float;
  default:
    return WGPUTextureFormat_Undefined;
  }
}

} // namespace granit::gpu::detail
