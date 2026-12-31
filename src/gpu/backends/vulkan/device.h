// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "backends/device_backend.h"
#include <granit/gpu/backend.h>

#include <caors/platform/config.h>

static_assert(caors::config::has_background_threads && caors::config::has_dynamic_libraries,
              "Vulkan 初始化和呈现清理需要后台线程，Volk 需要动态加载");

#if CAORS_PLATFORM_WINDOWS
#define VK_USE_PLATFORM_WIN32_KHR
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif CAORS_PLATFORM_LINUX
#define VK_USE_PLATFORM_WAYLAND_KHR
#if __has_include(<xcb/xcb.h>)
#define VK_USE_PLATFORM_XCB_KHR
#endif
#endif
#define VOLK_NAMESPACE
#include <algorithm>
#include <string>
#include <volk.h>

#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

static_assert(VK_HEADER_VERSION == 350 && VOLK_HEADER_VERSION == VK_HEADER_VERSION);

namespace granit::gpu::detail {

struct selection {
  VkInstance instance{};
  VolkInstanceTable functions{};
  VkPhysicalDevice physical{};
  std::uint32_t family{}, timestamp_bits{};
  double timestamp_period{};
  device_limits limits{};
  std::uint64_t atom{};
  bool swapchain{};
  bool khr_surface{}, ext_surface{};
  const char* maintenance{};

  bool can_swap();
  ~selection() {
    if (instance)
      functions.vkDestroyInstance(instance, nullptr);
  }
};
struct native_task {
  device_desc desc;
  bool adapter_only;
  presentation requested{};
  std::shared_ptr<selection> selected;
  VkDevice device{};
  VkPipelineCache cache{};
  VkQueue queue{};
  bool rendering{};
  bool depth_bias_clamp{}, bc{}, etc2{}, astc{};
  bool draw_parameters{};
  bool maintenance{}, khr_release{}, waiting_queue{};
  VolkDeviceTable functions{};
  // 仅设备线程借出和归还。每个池独占一个主命令缓冲，限制空闲池数量。
  struct command_slot {
    VkCommandPool pool{};
    VkCommandBuffer commands{};
  };
  std::array<command_slot, 8> idle_commands{};
  std::size_t idle_count{};
  std::thread worker;
  std::atomic<bool> done{};
  progress result{};
  ~native_task() {
    while (idle_count)
      functions.vkDestroyCommandPool(device, idle_commands[--idle_count].pool, nullptr);
    if (cache)
      functions.vkDestroyPipelineCache(device, cache, nullptr);
    if (device)
      functions.vkDestroyDevice(device, nullptr);
  }

  VkResult create_device(VkDevice& created);
  progress initialize();
};

template <class T>
void debug_object(native_task& task, T handle, VkObjectType type, const char* label) noexcept {
  auto apply = task.selected->functions.vkSetDebugUtilsObjectNameEXT;
  if (!apply || !handle)
    return;
  VkDebugUtilsObjectNameInfoEXT info{};
  info.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
  info.objectType = type;
  if constexpr (std::is_pointer_v<T>)
    info.objectHandle = reinterpret_cast<std::uintptr_t>(handle);
  else
    info.objectHandle = handle;
  info.pObjectName = label;
  apply(task.device, &info);
}
} // namespace granit::gpu::detail
