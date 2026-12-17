// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <granit/gpu/device.h>

struct HWND__;
struct HINSTANCE__;
struct xcb_connection_t;
struct wl_display;
struct wl_surface;

namespace granit::gpu {
/** 借用宿主句柄。窗口和连接须保持有效到 Surface 排空。 */
class surface_source {
  friend class detail::link;
  friend surface_source from_win32(HINSTANCE__*, HWND__*) noexcept;
  friend surface_source from_xcb(xcb_connection_t*, std::uint32_t) noexcept;
  friend surface_source from_wayland(wl_display*, wl_surface*) noexcept;
  friend surface_source from_canvas(std::string_view) noexcept;
  surface_source(surface_kind k, void* host, void* window, std::uint32_t id,
                 std::string_view text) noexcept
      : kind_(k), host_(host), window_(window), id_(id), text_(text) {}
  surface_kind kind_;
  void* host_;
  void* window_;
  std::uint32_t id_;
  std::string_view text_;
};
/** 同进程 Win32 模块和窗口。 */
inline surface_source from_win32(HINSTANCE__* module, HWND__* window) noexcept {
  return {surface_kind::win32, module, window, 0, {}};
}
/** XCB 连接与非零窗口编号。 */
inline surface_source from_xcb(xcb_connection_t* connection, std::uint32_t window) noexcept {
  return {surface_kind::xcb, connection, nullptr, window, {}};
}
/** 同一 Wayland 连接上的显示与表面。 */
inline surface_source from_wayland(wl_display* display, wl_surface* window) noexcept {
  return {surface_kind::wayland, display, window, 0, {}};
}
/** CSS 选择器借用至 create_surface 返回。 */
inline surface_source from_canvas(std::string_view selector) noexcept {
  return {surface_kind::canvas, nullptr, nullptr, 0, selector};
}
} // namespace granit::gpu
