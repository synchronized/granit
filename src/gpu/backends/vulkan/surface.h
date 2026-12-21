// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "device.h"

namespace granit::gpu::detail {

// 选择阶段只临时建立原生表面。公开身份属于宿主实例，各 Vulkan 选择各有实例表。
struct probe_surface {
  selection& gpu;
  VkSurfaceKHR handle{};
  ~probe_surface() {
    if (handle)
      gpu.functions.vkDestroySurfaceKHR(gpu.instance, handle, nullptr);
  }
  template <class F, class Info> bool create(F fn, const Info& info) noexcept {
    VkSurfaceKHR created{};
    if (!fn || fn(gpu.instance, &info, nullptr, &created) != VK_SUCCESS)
      return false;
    handle = created;
    return true;
  }
  bool open(const surface_target& t) noexcept {
    auto& api = gpu.functions;
    if (!api.vkDestroySurfaceKHR)
      return false;
    switch (t.source.kind()) {
#ifdef VK_USE_PLATFORM_WIN32_KHR
    case surface_kind::win32: {
      auto source = t;
      if (bind_target(source) != caors::errc::success)
        return false;
      VkWin32SurfaceCreateInfoKHR info{};
      info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
      info.hinstance = static_cast<HINSTANCE>(t.win32().instance);
      info.hwnd = static_cast<HWND>(t.win32().window);
      return create(api.vkCreateWin32SurfaceKHR, info);
    }
#endif
#ifdef VK_USE_PLATFORM_XCB_KHR
    case surface_kind::xcb: {
      VkXcbSurfaceCreateInfoKHR info{};
      info.sType = VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR;
      info.connection = static_cast<xcb_connection_t*>(t.xcb().connection);
      info.window = t.xcb().window;
      return create(api.vkCreateXcbSurfaceKHR, info);
    }
#endif
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
    case surface_kind::wayland: {
      VkWaylandSurfaceCreateInfoKHR info{};
      info.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
      info.display = static_cast<wl_display*>(t.wayland().display);
      info.surface = static_cast<wl_surface*>(t.wayland().surface);
      return create(api.vkCreateWaylandSurfaceKHR, info);
    }
#endif
    default:
      return false;
    }
  }
};
caors::result<surface_caps> probe(selection& gpu, const surface_target& t,
                                  probe_surface* keep = nullptr,
                                  VkSurfaceCapabilitiesKHR* result = nullptr);

} // namespace granit::gpu::detail
