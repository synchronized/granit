// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#define SDL_MAIN_USE_CALLBACKS 1
#include "viewer.h"
#include <SDL3/SDL_main.h>
#include <atomic>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/platform/detection.h>

#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#else
#include <CLI/CLI.hpp>
#endif

namespace {
struct window_output {
  bool shown = false;
#if CAORS_PLATFORM_WEB
  unsigned steps = 0;
  double started = 0;
  bool immediate = false;
  void schedule() {
    if (!shown)
      return;
    // 一帧需要多轮设备通知。每轮仍返回浏览器，呈现后或连续等待过久时让出到下一次刷新。
    // 即时回调可能在几毫秒内就跑完几十轮。按经过时间让出，另设轮数上限。
    const double now = emscripten_get_now();
    if (steps == 1)
      started = now;
    const bool next = steps != 0 && steps < 512 && now - started < 32;
    if (next != immediate) {
      check(emscripten_set_main_loop_timing(next ? EM_TIMING_SETIMMEDIATE : EM_TIMING_RAF, 1) == 0);
      immediate = next;
    }
    steps = next ? steps + 1 : 1;
  }
#endif
  void progress(SDL_Window* window, const char* message) {
    if constexpr (CAORS_PLATFORM_WEB)
      std::puts(message);
    else
      SDL_SetWindowTitle(window, message);
  }
  void textures_ready(std::uint64_t mip_us) {
    if constexpr (CAORS_PLATFORM_WEB)
      std::printf("mip-us %llu\n", static_cast<unsigned long long>(mip_us));
  }
  void ready(SDL_Window* window) {
#if CAORS_PLATFORM_WEB
    steps = 0;
#endif
    if (shown)
      return;
#if CAORS_PLATFORM_WEB
    check(SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "0"));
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
  caors::string environment;
  host h;
  std::atomic_bool stop_requested{};
  window_output output;
  caors::string path;
  loop driver;
  caors::task<void> start(bool direct) {
    co_await next_tick();
    co_await render_scene(h, window, {}, direct, output, nullptr, path.c_str());
  }
  session(window_owner w, gpu::instance root, caors::string model, const char* env, bool direct)
      : window(std::move(w)), environment(env ? env : ""),
        h{std::move(root), env ? environment.c_str() : nullptr}, path(std::move(model)),
        driver(h, start(direct)) {}
};

} // namespace

SDL_AppResult SDL_AppInit(void** state, int argc, char** argv) {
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
      return app.exit(error) == 0 ? SDL_APP_SUCCESS : SDL_APP_FAILURE;
    }
    if (!std::isfinite(exposure))
      throw std::runtime_error("曝光补偿必须是有限数值");
    const char* model = model_path.empty() ? nullptr : model_path.c_str();
    const char* env = environment.empty() ? nullptr : environment.c_str();
#endif
    // 浏览器加载时用短定时器，桌面限制空闲轮询频率。
    check(SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, CAORS_PLATFORM_WEB ? "250" : "1000"));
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
    *state = current.release();
    return SDL_APP_CONTINUE;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return SDL_APP_FAILURE;
  }
}

SDL_AppResult SDL_AppEvent(void* state, SDL_Event* event) {
  auto& current = *static_cast<session*>(state);
  // 其他线程推送的退出请求只置位。相机、ImGui 和取消操作均归主线程。
  if (event->type == SDL_EVENT_QUIT || event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
    current.stop_requested = true;
  else if (SDL_IsMainThread() && !current.stop_requested && !current.h.process_event(*event))
    current.stop_requested = true;
  return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void* state) {
  auto& current = *static_cast<session*>(state);
  try {
    if (current.stop_requested)
      current.driver.cancel();
    if (current.driver.tick())
      return SDL_APP_SUCCESS;
#if CAORS_PLATFORM_WEB
    current.output.schedule();
#endif
    return SDL_APP_CONTINUE;
  } catch (const stopped&) {
    return SDL_APP_SUCCESS;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    return SDL_APP_FAILURE;
  }
}

void SDL_AppQuit(void* state, SDL_AppResult result) {
  // 初始化失败和命令行提前返回时可能没有会话。SDL 随后自行调用 SDL_Quit。
  std::unique_ptr<session> owner(static_cast<session*>(state));
  bool closed = owner && result == SDL_APP_SUCCESS;
  owner.reset();
  if (ImGui::GetCurrentContext())
    ImGui::DestroyContext();
  if (closed)
    std::puts("查看器已关闭");
}
