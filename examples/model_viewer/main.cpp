// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "viewer.h"
#include <caors/containers/string.h>
#include <caors/containers/vector.h>

#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#endif

namespace {
struct window_output {
  bool shown = false;
  void ready(SDL_Window* window) {
    if (shown)
      return;
    shown = true;
    SDL_SetWindowTitle(window, "Granit");
    std::puts("拖动旋转 · 中键平移 · 滚轮缩放 · Home 复位 · Esc 退出");
  }

  auto encode_surface(display& out, rd::post_filter&, auto color) {
    return get(out.encode.to_surface(color));
  }
  caors::task<bool> present(window_owner& window, gpu::device& d, rg::execution& exec,
                            caors::vector<display>& displays, unsigned index,
                            unsigned ready_frames) {
    auto& out = displays[index];
    auto image = co_await out.acquire();
    if (!image || !(co_await out.show(d, exec, *image)))
      check(out.chain.request_reconfigure(out.config).ok());
    else if (ready_frames)
      ready(window.get());
    co_return true;
  }
  bool readback(unsigned ready_frames, SDL_Window* window, auto bytes, const auto&,
                const model_stream&) {
    update_window(window, bytes);
    if (ready_frames)
      ready(window);
    return true;
  }
};
// 会话持有模型路径，窗口与实例保留到所有任务退出。
struct session {
  window_owner window;
  host h;
  window_output output;
  caors::string path;
  loop driver;
  caors::task<void> start(bool direct) {
    co_await next_tick();
    co_await render_scene(h, window, {}, direct, output, nullptr, path.c_str());
  }
  session(window_owner w, gpu::instance root, caors::string model, const char* env, bool direct)
      : window(std::move(w)), h{std::move(root), env}, path(std::move(model)),
        driver(h, start(direct)) {}
};

void close_viewer() {
  if (ImGui::GetCurrentContext())
    ImGui::DestroyContext();
  SDL_Quit();
}

#if CAORS_PLATFORM_WEB
void frame(void* data) {
  auto* current = static_cast<session*>(data);
  bool failed = false;
  try {
    if (!current->driver.tick())
      return;
  } catch (const stopped&) {
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    failed = true;
  }
  emscripten_cancel_main_loop();
  std::unique_ptr<session> owner(current);
  owner.reset();
  close_viewer();
  if (!failed)
    std::puts("查看器已关闭");
}
#endif
} // namespace

int main(int argc, char** argv) {
  try {
    check(SDL_Init(SDL_INIT_VIDEO));
    window_owner window(SDL_CreateWindow("Granit · 正在加载模型", width, height, 0),
                        SDL_DestroyWindow);
    check(window != nullptr);
    auto kind = sdl::presentation_source();
    ImGui::CreateContext();
    gpu::instance_desc desc;
    if (kind.ok())
      desc.presentation_sources = std::span(&kind.value(), 1);
#ifdef GRANIT_VIEWER_HELMET
    constexpr bool helmet = true;
#else
    constexpr bool helmet = false;
#endif
    auto path = argc > 1 ? caors::string(argv[1]) : sample_path(helmet);
    const char* env = argc > 2 ? argv[2] : nullptr;
#ifdef GRANIT_VIEWER_HDR
    env = "/sky.hdr";
#endif
    auto current = std::make_unique<session>(std::move(window), get(gpu::create_instance(desc)),
                                             std::move(path), env, kind.ok());
#if CAORS_PLATFORM_WEB
    // 浏览器持有回调状态，关闭排空后由末次回调释放。
    emscripten_set_main_loop_arg(frame, current.release(), 0, 0);
    return 0;
#else
    current->driver.drive();
#endif
  } catch (const stopped&) {
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    close_viewer();
    return 1;
  }
  close_viewer();
  return 0;
}
