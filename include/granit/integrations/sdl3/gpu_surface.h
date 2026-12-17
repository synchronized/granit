// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>
#include <granit/gpu/surface_source.h>

namespace granit::integration::sdl3 {
/** 主线程初始化 SDL 视频后查询，用于创建实例。不支持的驱动返回 unsupported。 */
[[nodiscard]] inline caors::result<gpu::surface_kind> presentation_source() noexcept {
  auto* driver = SDL_GetCurrentVideoDriver();
  if (driver) {
    std::string_view name(driver);
    if (name == "windows")
      return gpu::surface_kind::win32;
    if (name == "wayland")
      return gpu::surface_kind::wayland;
    if (name == "emscripten")
      return gpu::surface_kind::canvas;
  }
  return caors::unexpected{caors::error{caors::errc::unsupported}};
}

/** 主线程借用窗口。失败不保留引用，成功时宿主须保持原生窗口有效至对应 Surface 排空。 */
[[nodiscard]] inline caors::result<gpu::surface> create_surface(const gpu::instance& owner,
                                                                SDL_Window* window) noexcept {
  auto props = window ? SDL_GetWindowProperties(window) : 0;
  if (!props)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  auto kind = presentation_source();
  if (kind.failed())
    return caors::unexpected{kind.error()};
  auto get = [props](const char* key) { return SDL_GetPointerProperty(props, key, nullptr); };
  switch (kind.value()) {
  case gpu::surface_kind::win32:
    return owner.create_surface(
        gpu::from_win32(static_cast<HINSTANCE__*>(get(SDL_PROP_WINDOW_WIN32_INSTANCE_POINTER)),
                        static_cast<HWND__*>(get(SDL_PROP_WINDOW_WIN32_HWND_POINTER))));
  case gpu::surface_kind::wayland:
    return owner.create_surface(
        gpu::from_wayland(static_cast<wl_display*>(get(SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER)),
                          static_cast<wl_surface*>(get(SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER))));
  case gpu::surface_kind::canvas:
    return owner.create_surface(gpu::from_canvas(
        SDL_GetStringProperty(props, SDL_PROP_WINDOW_EMSCRIPTEN_CANVAS_ID_STRING, "")));
  default:
    return caors::unexpected{caors::error{caors::errc::unsupported}};
  }
}
} // namespace granit::integration::sdl3
