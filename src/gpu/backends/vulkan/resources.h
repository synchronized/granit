// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "device.h"

namespace granit::gpu::detail {

inline VkFormat color_format(texture_format format) noexcept {
  switch (format) {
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
    auto& f = task.functions;
    if (handle && !borrowed)
      f.vkDestroyImage(task.device, handle, nullptr);
    if (memory)
      f.vkFreeMemory(task.device, memory, nullptr);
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
