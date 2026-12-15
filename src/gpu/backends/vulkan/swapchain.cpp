// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "swapchain.h"
#include "pipeline/bindings.h"
#include "resources.h"
#include "surface.h"

namespace granit::gpu::detail {

unsigned supported_sources() noexcept {
  unsigned mask{};
#ifdef VK_USE_PLATFORM_WIN32_KHR
  mask |= bit(surface_kind::win32);
#endif
#ifdef VK_USE_PLATFORM_XCB_KHR
  mask |= bit(surface_kind::xcb);
#endif
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
  mask |= bit(surface_kind::wayland);
#endif
  return mask;
}
caors::errc bind_target(surface_target& t, std::string_view) noexcept {
  if (!t.host || (t.kind == surface_kind::xcb ? !t.id : !t.window))
    return caors::errc::invalid_argument;
#ifdef VK_USE_PLATFORM_WIN32_KHR
  DWORD owner{};
  auto hwnd = static_cast<HWND>(t.window);
  if (!GetWindowThreadProcessId(hwnd, &owner) || owner != GetCurrentProcessId() ||
      reinterpret_cast<void*>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE)) != t.host)
    return caors::errc::invalid_argument;
#endif
  return caors::errc::success;
}
void unbind_target(surface_target&) noexcept {}
caors::result<surface_caps> probe(selection& gpu, const surface_target& t, probe_surface* keep,
                                  VkSurfaceCapabilitiesKHR* result) {
  auto unsupported = caors::unexpected{caors::error{caors::errc::unsupported}};
  if (!gpu.swapchain)
    return unsupported;
  probe_surface temporary{gpu};
  auto& surface = keep ? *keep : temporary;
  if (!surface.open(t))
    return unsupported;
  auto& api = gpu.functions;
  VkBool32 supported{};
  VkSurfaceCapabilitiesKHR caps{};
  if (api.vkGetPhysicalDeviceSurfaceSupportKHR(gpu.physical, gpu.family, surface.handle,
                                               &supported) != VK_SUCCESS ||
      !supported ||
      api.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu.physical, surface.handle, &caps) !=
          VK_SUCCESS ||
      !(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
    return unsupported;
  if (result)
    *result = caps;
  auto list = [&]<class T>(auto query, std::vector<T>& values) {
    std::uint32_t count{};
    if (query(gpu.physical, surface.handle, &count, nullptr) != VK_SUCCESS || !count)
      return false;
    values.resize(count);
    if (query(gpu.physical, surface.handle, &count, values.data()) != VK_SUCCESS)
      return false;
    values.resize(count);
    return true;
  };
  std::vector<VkSurfaceFormatKHR> formats;
  std::vector<VkPresentModeKHR> modes;
  if (!list(api.vkGetPhysicalDeviceSurfaceFormatsKHR, formats) ||
      !list(api.vkGetPhysicalDeviceSurfacePresentModesKHR, modes))
    return unsupported;
  bool rgba = false, bgra = false;
  for (auto format : formats) {
    if (format.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
      continue;
    rgba |= format.format == VK_FORMAT_R8G8B8A8_UNORM;
    bgra |= format.format == VK_FORMAT_B8G8R8A8_UNORM;
  }
  if (!rgba && !bgra)
    return unsupported;
  auto has = [&](auto mode) { return std::find(modes.begin(), modes.end(), mode) != modes.end(); };
  return caps_builder::make(rgba, bgra, has(VK_PRESENT_MODE_MAILBOX_KHR),
                            has(VK_PRESENT_MODE_IMMEDIATE_KHR));
}
bool presentation_busy(native_task& task) noexcept { return task.waiting_queue; }
namespace {
struct window_chain final : native_chain {
  native_task& task;
  probe_surface surface;
  VkSwapchainKHR handle{};
  std::thread worker;
  std::atomic<bool> done{};
  struct slot {
    VkImage image{};
    VkSemaphore rendered{};
    VkFence presented{};
    bool pending{};
  };
  std::vector<slot> images;
  VkFence available{};
  std::uint32_t index{};
  bool held{}, suboptimal{}, queued{}, unknown{};
  std::thread idle;
  std::atomic<bool> finished{};
  VkResult idle_result{};
  acquire_error acquire(resource_record&) noexcept override;
  present_receipt present() noexcept override;
  bool retire() noexcept override;
  explicit window_chain(native_task& owner) : task(owner), surface{*owner.selected} {}
  ~window_chain() override {
    auto& api = task.functions;
    for (auto& entry : images) {
      if (entry.rendered)
        api.vkDestroySemaphore(task.device, entry.rendered, nullptr);
      if (entry.presented)
        api.vkDestroyFence(task.device, entry.presented, nullptr);
    }
    if (available)
      api.vkDestroyFence(task.device, available, nullptr);
    if (handle)
      task.functions.vkDestroySwapchainKHR(task.device, handle, nullptr);
  }
  bool complete() noexcept override {
    if (!done.load(std::memory_order_acquire))
      return false;
    if (worker.joinable())
      worker.join();
    return true;
  }
  caors::errc open(const surface_target& t) {
    using caors::errc;
    VkSurfaceCapabilitiesKHR limits{};
    auto caps = probe(*task.selected, t, &surface, &limits);
    if (!caps.ok() || !supports(caps.value(), actual))
      return errc::unsupported;
    auto& pixels = actual.pixels;
    if (!pixels.width || !pixels.height)
      return errc::success;
    if (limits.currentExtent.width != UINT32_MAX) {
      pixels = {limits.currentExtent.width, limits.currentExtent.height};
    } else {
      pixels.width =
          std::clamp(pixels.width, limits.minImageExtent.width, limits.maxImageExtent.width);
      pixels.height =
          std::clamp(pixels.height, limits.minImageExtent.height, limits.maxImageExtent.height);
    }
    if (!pixels.width || !pixels.height)
      return errc::success;
    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = surface.handle;
    info.minImageCount = limits.minImageCount;
    if (!limits.maxImageCount || limits.maxImageCount > info.minImageCount)
      ++info.minImageCount;
    info.imageFormat = color_format(actual.color.format);
    info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    info.imageExtent = {pixels.width, pixels.height};
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = limits.currentTransform;
    info.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
        limits.supportedCompositeAlpha & (0u - limits.supportedCompositeAlpha));
    info.presentMode = actual.mode == present_mode::mailbox     ? VK_PRESENT_MODE_MAILBOX_KHR
                       : actual.mode == present_mode::immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR
                                                                : VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    VkSwapchainKHR created{};
    auto status = task.functions.vkCreateSwapchainKHR(task.device, &info, nullptr, &created);
    if (status == VK_SUCCESS) {
      handle = created;
      auto& api = task.functions;
      std::uint32_t count{};
      if (api.vkGetSwapchainImagesKHR(task.device, handle, &count, nullptr) != VK_SUCCESS || !count)
        return errc::backend_failure;
      std::vector<VkImage> native(count);
      if (api.vkGetSwapchainImagesKHR(task.device, handle, &count, native.data()) != VK_SUCCESS)
        return errc::backend_failure;
      images.resize(count);
      VkFenceCreateInfo fence{};
      fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      VkSemaphoreCreateInfo sem{};
      sem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      VkFence acquired{};
      if (api.vkCreateFence(task.device, &fence, nullptr, &acquired) != VK_SUCCESS)
        return errc::backend_failure;
      available = acquired;
      for (std::uint32_t i = 0; i < count; ++i) {
        images[i].image = native[i];
        VkSemaphore signal{};
        if (api.vkCreateSemaphore(task.device, &sem, nullptr, &signal) != VK_SUCCESS)
          return errc::backend_failure;
        images[i].rendered = signal;
        if (task.maintenance) {
          VkFence proof{};
          if (api.vkCreateFence(task.device, &fence, nullptr, &proof) != VK_SUCCESS)
            return errc::backend_failure;
          images[i].presented = proof;
        }
      }
      return errc::success;
    }
    lost = status == VK_ERROR_DEVICE_LOST;
    if (status == VK_ERROR_OUT_OF_HOST_MEMORY || status == VK_ERROR_OUT_OF_DEVICE_MEMORY)
      return errc::out_of_memory;
    return errc::backend_failure;
  }
};
// 零超时取得。返回前须观察取得 Fence，才可复用同一图像的呈现等待信号量。
acquire_error window_chain::acquire(resource_record& view) noexcept {
  using caors::errc;
  using enum acquire_issue;
  auto& api = task.functions;
  auto device = task.device;
  if (!held) {
    auto result = api.vkResetFences(device, 1, &available);
    if (result == VK_SUCCESS)
      result = api.vkAcquireNextImageKHR(device, handle, 0, VK_NULL_HANDLE, available, &index);
    if (result == VK_TIMEOUT || result == VK_NOT_READY)
      return {not_ready, errc::pending};
    if (result == VK_ERROR_OUT_OF_DATE_KHR)
      return {outdated, errc::backend_failure};
    if (result == VK_ERROR_SURFACE_LOST_KHR)
      return {surface_lost, errc::backend_failure};
    if (result == VK_ERROR_DEVICE_LOST) {
      lost = true;
      return {device_lost, errc::backend_failure};
    }
    suboptimal = result == VK_SUBOPTIMAL_KHR;
    if (!suboptimal && result != VK_SUCCESS)
      return {failed, errc::backend_failure};
    held = true;
  }
  auto& slot = images[index];
  auto result = api.vkWaitForFences(device, 1, &available, VK_TRUE, 0);
  if (result == VK_SUCCESS && slot.pending) {
    result = api.vkWaitForFences(device, 1, &slot.presented, VK_TRUE, 0);
    if (result == VK_SUCCESS) {
      slot.pending = false;
      result = api.vkResetFences(device, 1, &slot.presented);
    }
  }
  if (result == VK_TIMEOUT)
    return {not_ready, errc::pending};
  if (result == VK_ERROR_DEVICE_LOST) {
    lost = true;
    return {device_lost, errc::backend_failure};
  }
  if (result != VK_SUCCESS)
    return {failed, errc::backend_failure};
  auto* image = new (std::nothrow) image_allocation(task);
  if (!image)
    return {failed, errc::out_of_memory};
  image->handle = slot.image;
  image->borrowed = true;
  image->format = color_format(actual.color.format);
  view.parent->native.reset(image);
  view.native.reset(create_view(task, *image, view.view));
  if (!view.native)
    return {failed, errc::out_of_memory};
  if (view.native->lost) {
    lost = true;
    return {device_lost, errc::backend_failure};
  }
  if (view.native->code != errc::success)
    return {failed, view.native->code};
  return {};
}
present_receipt window_chain::present() noexcept {
  using caors::errc;
  using enum present_disposition;
  auto& slot = images[index];
  VkPresentInfoKHR info{};
  info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  info.swapchainCount = 1;
  info.pSwapchains = &handle;
  info.pImageIndices = &index;
  info.waitSemaphoreCount = 1;
  info.pWaitSemaphores = &slot.rendered;
  VkSwapchainPresentFenceInfoKHR proof{};
  if (task.maintenance) {
    proof.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR;
    proof.swapchainCount = 1;
    proof.pFences = &slot.presented;
    info.pNext = &proof;
  }
  auto status = task.functions.vkQueuePresentKHR(task.queue, &info);
  if (status == VK_ERROR_OUT_OF_DEVICE_MEMORY || status == VK_ERROR_OUT_OF_HOST_MEMORY)
    return {retained, target_state::ready, errc::out_of_memory};
  held = false;
  if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR && status != VK_ERROR_OUT_OF_DATE_KHR &&
      status != VK_ERROR_SURFACE_LOST_KHR) {
    lost = status == VK_ERROR_DEVICE_LOST;
    unknown = !lost;
    return {indeterminate, target_state::failed, errc::backend_failure};
  }
  this->queued = true;
  slot.pending = task.maintenance;
  if (status == VK_ERROR_SURFACE_LOST_KHR)
    return {present_disposition::queued, target_state::lost, errc::backend_failure};
  if (status == VK_ERROR_OUT_OF_DATE_KHR)
    return {present_disposition::queued, target_state::outdated, errc::backend_failure};
  return {present_disposition::queued,
          (suboptimal || status == VK_SUBOPTIMAL_KHR) ? target_state::outdated
                                                      : target_state::ready,
          {}};
}

bool window_chain::retire() noexcept {
  auto& api = task.functions;
  if (unknown) {
    code = caors::errc::backend_failure;
    return false;
  }
  if (held) {
    auto result = api.vkWaitForFences(task.device, 1, &available, VK_TRUE, 0);
    if (result == VK_TIMEOUT)
      return false;
    if (result == VK_SUCCESS && task.maintenance) {
      VkReleaseSwapchainImagesInfoKHR release{};
      release.sType = VK_STRUCTURE_TYPE_RELEASE_SWAPCHAIN_IMAGES_INFO_KHR;
      release.swapchain = handle;
      release.imageIndexCount = 1;
      release.pImageIndices = &index;
      result = task.khr_release ? api.vkReleaseSwapchainImagesKHR(task.device, &release)
                                : api.vkReleaseSwapchainImagesEXT(task.device, &release);
    }
    if (result == VK_ERROR_DEVICE_LOST)
      lost = true;
    else if (result != VK_SUCCESS) {
      code = caors::errc::backend_failure;
      return false;
    }
    held = false;
  }
  if (!queued)
    return true;
  if (task.maintenance) {
    for (auto& entry : images) {
      if (!entry.pending)
        continue;
      auto result = api.vkWaitForFences(task.device, 1, &entry.presented, VK_TRUE, 0);
      if (result == VK_TIMEOUT)
        return false;
      if (result == VK_ERROR_DEVICE_LOST)
        lost = true;
      else if (result != VK_SUCCESS) {
        code = caors::errc::backend_failure;
        return false;
      }
      entry.pending = false;
    }
    return true;
  }
  // ADR-010：仅在旧代退出时占用呈现队列，宿主轮询不等待驱动。
  if (idle.joinable()) {
    if (!finished.load(std::memory_order_acquire))
      return false;
    idle.join();
    task.waiting_queue = false;
    if (idle_result == VK_ERROR_DEVICE_LOST)
      lost = true;
    else if (idle_result != VK_SUCCESS) {
      unknown = true;
      code = caors::errc::backend_failure;
      return false;
    }
    return true;
  }
  if (task.waiting_queue)
    return false;
#if defined(__cpp_exceptions)
  try {
#endif
    idle = std::thread([this] {
      idle_result = task.functions.vkQueueWaitIdle(task.queue);
      finished.store(true, std::memory_order_release);
    });
    task.waiting_queue = true;
#if defined(__cpp_exceptions)
  } catch (...) {
    code = caors::errc::out_of_memory;
  }
#endif
  return false;
}
}
const VkSemaphore* render_signal(native_chain& target) noexcept {
  auto& chain = static_cast<window_chain&>(target);
  return &chain.images[chain.index].rendered;
}
native_chain* configure_target(native_task& task, const surface_target& t,
                               swapchain_desc desc) noexcept {
  auto* out = new (std::nothrow) window_chain(task);
  if (!out)
    return nullptr;
  out->actual = desc;
  // Win32 驱动可能向窗口线程发送消息，宿主必须能继续泵送事件。
#if defined(__cpp_exceptions)
  try {
#endif
    out->worker = std::thread([out, t] {
#if defined(__cpp_exceptions)
      try {
#endif
        out->code = out->open(t);
#if defined(__cpp_exceptions)
      } catch (...) {
        out->code = caors::errc::out_of_memory;
      }
#endif
      out->done.store(true, std::memory_order_release);
    });
#if defined(__cpp_exceptions)
  } catch (...) {
    delete out;
    return nullptr;
  }
#endif
  return out;
}

caors::result<surface_caps> inspect_target(native_task& task, const surface_target& t) noexcept {
#if defined(__cpp_exceptions)
  try {
#endif
    return probe(*task.selected, t);
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
#endif
}

} // namespace granit::gpu::detail
