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
  cb.userdata1 = out;
  cb.callback = [](WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView, void* data,
                   void* context) {
    auto& value = *static_cast<T*>(data);
    if (status != WGPUPopErrorScopeStatus_Success || type != WGPUErrorType_NoError)
      value.code = type == WGPUErrorType_OutOfMemory ? caors::errc::out_of_memory
                                                     : caors::errc::backend_failure;
    --value.pending;
    signal_callback(context);
  };
  out->pending = 3;
  for (int i = 0; i < 3; ++i) {
    arm_callback(cb, task.channel.get());
    if (!wgpuDevicePopErrorScope(task.device, cb).id) {
      signal_callback(cb.userdata2);
      --out->pending;
      out->code = caors::errc::backend_failure;
    }
  }
  return out;
}
inline WGPUTextureFormat color_format(texture_format format) noexcept {
  switch (format) {
  case texture_format::r8_unorm:
    return WGPUTextureFormat_R8Unorm;
  case texture_format::rg8_unorm:
    return WGPUTextureFormat_RG8Unorm;
  case texture_format::rgba8_unorm_srgb:
    return WGPUTextureFormat_RGBA8UnormSrgb;
  case texture_format::bc1_rgba_unorm:
    return WGPUTextureFormat_BC1RGBAUnorm;
  case texture_format::bc1_rgba_unorm_srgb:
    return WGPUTextureFormat_BC1RGBAUnormSrgb;
  case texture_format::bc3_rgba_unorm:
    return WGPUTextureFormat_BC3RGBAUnorm;
  case texture_format::bc3_rgba_unorm_srgb:
    return WGPUTextureFormat_BC3RGBAUnormSrgb;
  case texture_format::bc5_rg_unorm:
    return WGPUTextureFormat_BC5RGUnorm;
  case texture_format::bc7_rgba_unorm:
    return WGPUTextureFormat_BC7RGBAUnorm;
  case texture_format::bc7_rgba_unorm_srgb:
    return WGPUTextureFormat_BC7RGBAUnormSrgb;
  case texture_format::astc_4x4_unorm:
    return WGPUTextureFormat_ASTC4x4Unorm;
  case texture_format::astc_4x4_unorm_srgb:
    return WGPUTextureFormat_ASTC4x4UnormSrgb;
  case texture_format::astc_5x4_unorm:
    return WGPUTextureFormat_ASTC5x4Unorm;
  case texture_format::astc_5x4_unorm_srgb:
    return WGPUTextureFormat_ASTC5x4UnormSrgb;
  case texture_format::astc_5x5_unorm:
    return WGPUTextureFormat_ASTC5x5Unorm;
  case texture_format::astc_5x5_unorm_srgb:
    return WGPUTextureFormat_ASTC5x5UnormSrgb;
  case texture_format::astc_6x5_unorm:
    return WGPUTextureFormat_ASTC6x5Unorm;
  case texture_format::astc_6x5_unorm_srgb:
    return WGPUTextureFormat_ASTC6x5UnormSrgb;
  case texture_format::astc_6x6_unorm:
    return WGPUTextureFormat_ASTC6x6Unorm;
  case texture_format::astc_6x6_unorm_srgb:
    return WGPUTextureFormat_ASTC6x6UnormSrgb;
  case texture_format::astc_8x5_unorm:
    return WGPUTextureFormat_ASTC8x5Unorm;
  case texture_format::astc_8x5_unorm_srgb:
    return WGPUTextureFormat_ASTC8x5UnormSrgb;
  case texture_format::astc_8x6_unorm:
    return WGPUTextureFormat_ASTC8x6Unorm;
  case texture_format::astc_8x6_unorm_srgb:
    return WGPUTextureFormat_ASTC8x6UnormSrgb;
  case texture_format::astc_8x8_unorm:
    return WGPUTextureFormat_ASTC8x8Unorm;
  case texture_format::astc_8x8_unorm_srgb:
    return WGPUTextureFormat_ASTC8x8UnormSrgb;
  case texture_format::astc_10x5_unorm:
    return WGPUTextureFormat_ASTC10x5Unorm;
  case texture_format::astc_10x5_unorm_srgb:
    return WGPUTextureFormat_ASTC10x5UnormSrgb;
  case texture_format::astc_10x6_unorm:
    return WGPUTextureFormat_ASTC10x6Unorm;
  case texture_format::astc_10x6_unorm_srgb:
    return WGPUTextureFormat_ASTC10x6UnormSrgb;
  case texture_format::astc_10x8_unorm:
    return WGPUTextureFormat_ASTC10x8Unorm;
  case texture_format::astc_10x8_unorm_srgb:
    return WGPUTextureFormat_ASTC10x8UnormSrgb;
  case texture_format::astc_10x10_unorm:
    return WGPUTextureFormat_ASTC10x10Unorm;
  case texture_format::astc_10x10_unorm_srgb:
    return WGPUTextureFormat_ASTC10x10UnormSrgb;
  case texture_format::astc_12x10_unorm:
    return WGPUTextureFormat_ASTC12x10Unorm;
  case texture_format::astc_12x10_unorm_srgb:
    return WGPUTextureFormat_ASTC12x10UnormSrgb;
  case texture_format::astc_12x12_unorm:
    return WGPUTextureFormat_ASTC12x12Unorm;
  case texture_format::astc_12x12_unorm_srgb:
    return WGPUTextureFormat_ASTC12x12UnormSrgb;
  case texture_format::etc2_rgb8_unorm:
    return WGPUTextureFormat_ETC2RGB8Unorm;
  case texture_format::etc2_rgb8_unorm_srgb:
    return WGPUTextureFormat_ETC2RGB8UnormSrgb;
  case texture_format::etc2_rgb8a1_unorm:
    return WGPUTextureFormat_ETC2RGB8A1Unorm;
  case texture_format::etc2_rgb8a1_unorm_srgb:
    return WGPUTextureFormat_ETC2RGB8A1UnormSrgb;
  case texture_format::etc2_rgba8_unorm:
    return WGPUTextureFormat_ETC2RGBA8Unorm;
  case texture_format::etc2_rgba8_unorm_srgb:
    return WGPUTextureFormat_ETC2RGBA8UnormSrgb;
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
