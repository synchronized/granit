// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "viewer.h"
#include <caors/containers/string.h>
#include <caors/containers/vector.h>

namespace {
struct window_output {
  auto encode_surface(display& out, rd::post_filter&, auto color) {
    return get(out.encode.to_surface(color));
  }
  caors::task<bool> present(window_owner&, gpu::device& d, rg::execution& exec,
                            caors::vector<display>& displays, unsigned index, unsigned) {
    auto& out = displays[index];
    auto image = co_await out.acquire();
    if (!image || !(co_await out.show(d, exec, *image)))
      check(out.chain.request_reconfigure(out.config).ok());
    co_return true;
  }
  bool readback(unsigned, SDL_Window* window, auto bytes, const auto&) {
    update_window(window, bytes);
    return true;
  }
};
} // namespace

int main(int argc, char** argv) {
  try {
#ifdef GRANIT_VIEWER_HELMET
    constexpr bool helmet = true;
#else
    constexpr bool helmet = false;
#endif
    auto path = argc > 1 ? caors::string(argv[1]) : sample_path(helmet);
    auto parts = viewer::load(path.c_str());
    check(SDL_Init(SDL_INIT_VIDEO));
    window_owner window(SDL_CreateWindow("Granit", width, height, 0), SDL_DestroyWindow);
    check(window != nullptr);
    auto kind = sdl::presentation_source();
    ImGui::CreateContext();
    try {
      gpu::instance_desc desc;
      if (kind.ok())
        desc.presentation_sources = std::span(&kind.value(), 1);
      host h{get(gpu::create_instance(desc))};
      window_output output;
      run(h, window, parts, kind.ok(), output);
    } catch (const stopped&) {
      // 关闭窗口或按 Esc 时，栈上的资源已按依赖顺序释放。
    } catch (...) {
      ImGui::DestroyContext();
      throw;
    }
    ImGui::DestroyContext();
    window.reset();
    SDL_Quit();
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    SDL_Quit();
    return 1;
  }
}
