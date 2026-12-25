// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "viewer.h"
#include <caors/containers/string.h>
#include <caors/containers/vector.h>

#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#else
#include <CLI/CLI.hpp>
#endif

namespace {
struct window_output {
  bool shown = false;
  void ready(SDL_Window* window) {
    if (shown)
      return;
#if CAORS_PLATFORM_WEB
    // 第一张完整画面呈现后恢复浏览器帧节奏，避免常驻高频轮询。
    check(emscripten_set_main_loop_timing(EM_TIMING_RAF, 1) == 0);
#endif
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
    gpu::pixel_extent extent{width, height};
    float exposure = .45f;
#if CAORS_PLATFORM_WEB
    const char* model = argc > 1 ? argv[1] : nullptr;
    const char* env = argc > 2 ? argv[2] : nullptr;
#ifdef GRANIT_VIEWER_HDR
    env = "/sky.hdr";
#endif
#else
    std::string model_path, environment;
    CLI::App app{"Granit 模型查看器"};
    app.add_option("model,--model", model_path, "glTF 或 GLB 模型")->check(CLI::ExistingFile);
    app.add_option("environment,--environment", environment, "等距柱状 HDR 环境图")
        ->check(CLI::ExistingFile);
    app.add_option("--width", extent.width, "窗口宽度")
        ->check(CLI::Range(1, 16384))
        ->capture_default_str();
    app.add_option("--height", extent.height, "窗口高度")
        ->check(CLI::Range(1, 16384))
        ->capture_default_str();
    app.add_option("--exposure", exposure, "曝光补偿 EV")
        ->check(CLI::Range(-3.f, 3.f))
        ->capture_default_str();
    try {
      app.parse(argc, argv);
    } catch (const CLI::ParseError& error) {
      return app.exit(error) == 0 ? 0 : 1;
    }
    if (!std::isfinite(exposure))
      throw std::runtime_error("曝光补偿必须是有限数值");
    const char* model = model_path.empty() ? nullptr : model_path.c_str();
    const char* env = environment.empty() ? nullptr : environment.c_str();
#endif
    check(SDL_Init(SDL_INIT_VIDEO));
    window_owner window(
        SDL_CreateWindow("Granit · 正在加载模型", int(extent.width), int(extent.height), 0),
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
    auto path = model ? caors::string(model) : sample_path(helmet);
    auto current = std::make_unique<session>(std::move(window), get(gpu::create_instance(desc)),
                                             std::move(path), env, kind.ok());
    current->h.extent = extent;
    current->h.exposure = exposure;
#if CAORS_PLATFORM_WEB
    // 加载期每轮只推进一步。用短定时器让异步完成有机会在两次刷新间发布。
    // 浏览器持有回调状态，关闭排空后由末次回调释放。
    constexpr int loading_tick_ms = 4;
    emscripten_set_main_loop_arg(frame, current.release(), 1000 / loading_tick_ms, 0);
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
