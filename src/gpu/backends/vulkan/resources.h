// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "../../../shared/cpu_profile.h"
#include "device.h"

namespace granit::gpu::detail {

inline VkFormat color_format(texture_format format) noexcept {
  switch (format) {
  case texture_format::r8_unorm:
    return VK_FORMAT_R8_UNORM;
  case texture_format::rg8_unorm:
    return VK_FORMAT_R8G8_UNORM;
  case texture_format::rgba8_unorm_srgb:
    return VK_FORMAT_R8G8B8A8_SRGB;
  case texture_format::bc1_rgba_unorm:
    return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
  case texture_format::bc1_rgba_unorm_srgb:
    return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
  case texture_format::bc3_rgba_unorm:
    return VK_FORMAT_BC3_UNORM_BLOCK;
  case texture_format::bc3_rgba_unorm_srgb:
    return VK_FORMAT_BC3_SRGB_BLOCK;
  case texture_format::bc5_rg_unorm:
    return VK_FORMAT_BC5_UNORM_BLOCK;
  case texture_format::bc7_rgba_unorm:
    return VK_FORMAT_BC7_UNORM_BLOCK;
  case texture_format::bc7_rgba_unorm_srgb:
    return VK_FORMAT_BC7_SRGB_BLOCK;
  case texture_format::astc_4x4_unorm:
    return VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
  case texture_format::astc_4x4_unorm_srgb:
    return VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
  case texture_format::astc_5x4_unorm:
    return VK_FORMAT_ASTC_5x4_UNORM_BLOCK;
  case texture_format::astc_5x4_unorm_srgb:
    return VK_FORMAT_ASTC_5x4_SRGB_BLOCK;
  case texture_format::astc_5x5_unorm:
    return VK_FORMAT_ASTC_5x5_UNORM_BLOCK;
  case texture_format::astc_5x5_unorm_srgb:
    return VK_FORMAT_ASTC_5x5_SRGB_BLOCK;
  case texture_format::astc_6x5_unorm:
    return VK_FORMAT_ASTC_6x5_UNORM_BLOCK;
  case texture_format::astc_6x5_unorm_srgb:
    return VK_FORMAT_ASTC_6x5_SRGB_BLOCK;
  case texture_format::astc_6x6_unorm:
    return VK_FORMAT_ASTC_6x6_UNORM_BLOCK;
  case texture_format::astc_6x6_unorm_srgb:
    return VK_FORMAT_ASTC_6x6_SRGB_BLOCK;
  case texture_format::astc_8x5_unorm:
    return VK_FORMAT_ASTC_8x5_UNORM_BLOCK;
  case texture_format::astc_8x5_unorm_srgb:
    return VK_FORMAT_ASTC_8x5_SRGB_BLOCK;
  case texture_format::astc_8x6_unorm:
    return VK_FORMAT_ASTC_8x6_UNORM_BLOCK;
  case texture_format::astc_8x6_unorm_srgb:
    return VK_FORMAT_ASTC_8x6_SRGB_BLOCK;
  case texture_format::astc_8x8_unorm:
    return VK_FORMAT_ASTC_8x8_UNORM_BLOCK;
  case texture_format::astc_8x8_unorm_srgb:
    return VK_FORMAT_ASTC_8x8_SRGB_BLOCK;
  case texture_format::astc_10x5_unorm:
    return VK_FORMAT_ASTC_10x5_UNORM_BLOCK;
  case texture_format::astc_10x5_unorm_srgb:
    return VK_FORMAT_ASTC_10x5_SRGB_BLOCK;
  case texture_format::astc_10x6_unorm:
    return VK_FORMAT_ASTC_10x6_UNORM_BLOCK;
  case texture_format::astc_10x6_unorm_srgb:
    return VK_FORMAT_ASTC_10x6_SRGB_BLOCK;
  case texture_format::astc_10x8_unorm:
    return VK_FORMAT_ASTC_10x8_UNORM_BLOCK;
  case texture_format::astc_10x8_unorm_srgb:
    return VK_FORMAT_ASTC_10x8_SRGB_BLOCK;
  case texture_format::astc_10x10_unorm:
    return VK_FORMAT_ASTC_10x10_UNORM_BLOCK;
  case texture_format::astc_10x10_unorm_srgb:
    return VK_FORMAT_ASTC_10x10_SRGB_BLOCK;
  case texture_format::astc_12x10_unorm:
    return VK_FORMAT_ASTC_12x10_UNORM_BLOCK;
  case texture_format::astc_12x10_unorm_srgb:
    return VK_FORMAT_ASTC_12x10_SRGB_BLOCK;
  case texture_format::astc_12x12_unorm:
    return VK_FORMAT_ASTC_12x12_UNORM_BLOCK;
  case texture_format::astc_12x12_unorm_srgb:
    return VK_FORMAT_ASTC_12x12_SRGB_BLOCK;
  case texture_format::etc2_rgb8_unorm:
    return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
  case texture_format::etc2_rgb8_unorm_srgb:
    return VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK;
  case texture_format::etc2_rgb8a1_unorm:
    return VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK;
  case texture_format::etc2_rgb8a1_unorm_srgb:
    return VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK;
  case texture_format::etc2_rgba8_unorm:
    return VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
  case texture_format::etc2_rgba8_unorm_srgb:
    return VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
  case texture_format::rgba8_unorm:
    return VK_FORMAT_R8G8B8A8_UNORM;
  case texture_format::bgra8_unorm:
    return VK_FORMAT_B8G8R8A8_UNORM;
  case texture_format::rgba16_float:
    return VK_FORMAT_R16G16B16A16_SFLOAT;
  default:
    return VK_FORMAT_UNDEFINED;
  }
}
struct image_allocation final : native_resource {
  VkFormat format{};
  bool borrowed{};
  native_task& task;
  VkImage handle{};
  VkDeviceMemory memory{};
  explicit image_allocation(native_task& owner) : task(owner) {}
  ~image_allocation() override {
    GRANIT_PROFILE_DETAIL("gpu.vk.destroy_image");
    auto& f = task.functions;
    if (handle && !borrowed)
      f.vkDestroyImage(task.device, handle, nullptr);
    if (memory) {
      GRANIT_PROFILE_DETAIL("gpu.vk.free_image_memory");
      f.vkFreeMemory(task.device, memory, nullptr);
    }
  }
  VkResult init(texture_desc, memory_account&) noexcept;
};
struct view_allocation final : native_resource {
  native_task& task;
  VkImageView handle{};
  explicit view_allocation(native_task& owner) : task(owner) {}
  ~view_allocation() override {
    if (handle)
      task.functions.vkDestroyImageView(task.device, handle, nullptr);
  }
};
struct allocation final : native_resource {
  native_task& task;
  VkBuffer handle{};
  VkDeviceMemory memory{};
  explicit allocation(native_task& t) : task(t) {}
  caors::errc begin_map(std::byte*& ptr) noexcept override;
  caors::errc end_map(bool flush) noexcept override;
  ~allocation() override {
    GRANIT_PROFILE_DETAIL("gpu.vk.destroy_buffer");
    auto& f = task.functions;
    if (handle)
      f.vkDestroyBuffer(task.device, handle, nullptr);
    if (memory)
      f.vkFreeMemory(task.device, memory, nullptr);
  }
  VkResult init(buffer_desc desc, memory_account& account, VkMemoryPropertyFlags required = 0,
                bool page = false) noexcept;
};
struct sampler_allocation final : native_resource {
  native_task& task;
  VkSampler handle{};
  explicit sampler_allocation(native_task& owner) : task(owner) {}
  ~sampler_allocation() override {
    if (handle)
      task.functions.vkDestroySampler(task.device, handle, nullptr);
  }
};
native_resource* finish(native_resource* out, VkResult result) noexcept;

} // namespace granit::gpu::detail
