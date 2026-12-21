// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <granit/gpu/device.h>

namespace granit::gpu {
namespace detail {
struct surface_target;
}

/** 借用宿主句柄。窗口和连接须保持有效到 Surface 排空，创建时检查参数。 */
class surface_source {
public:
  /** 同进程 Win32 模块 HINSTANCE 和窗口 HWND。 */
  [[nodiscard]] static constexpr surface_source win32(void* instance, void* window) noexcept {
    return surface_source(win32_source{instance, window});
  }
  /** XCB 连接与非零窗口编号。 */
  [[nodiscard]] static constexpr surface_source xcb(void* connection,
                                                    std::uint32_t window) noexcept {
    return surface_source(xcb_source{connection, window});
  }
  /** 同一 Wayland 连接上的 wl_display 和 wl_surface。 */
  [[nodiscard]] static constexpr surface_source wayland(void* display, void* surface) noexcept {
    return surface_source(wayland_source{display, surface});
  }
  /** CSS 选择器借用至 create_surface 返回。 */
  [[nodiscard]] static constexpr surface_source canvas(std::string_view selector) noexcept {
    return surface_source(canvas_source{selector});
  }
  /** 返回创建实例时应声明的来源种类。 */
  [[nodiscard]] constexpr surface_kind kind() const noexcept { return kind_; }

private:
  friend struct detail::surface_target;
  struct win32_source {
    void* instance;
    void* window;
  };
  struct xcb_source {
    void* connection;
    std::uint32_t window;
  };
  struct wayland_source {
    void* display;
    void* surface;
  };
  struct canvas_source {
    std::string_view selector;
  };

  explicit constexpr surface_source(win32_source s) noexcept
      : kind_(surface_kind::win32), win32_(s) {}
  explicit constexpr surface_source(xcb_source s) noexcept : kind_(surface_kind::xcb), xcb_(s) {}
  explicit constexpr surface_source(wayland_source s) noexcept
      : kind_(surface_kind::wayland), wayland_(s) {}
  explicit constexpr surface_source(canvas_source s) noexcept
      : kind_(surface_kind::canvas), canvas_(s) {}

  surface_kind kind_;
  union {
    win32_source win32_;
    xcb_source xcb_;
    wayland_source wayland_;
    canvas_source canvas_;
  };
};
} // namespace granit::gpu
