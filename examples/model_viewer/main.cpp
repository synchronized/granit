// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#define SDL_MAIN_USE_CALLBACKS 1
#include "platform.h"
#include "viewer.h"
#include <SDL3/SDL_main.h>
#include <atomic>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>

namespace {
struct window_output : viewer::platform {
  viewer::frame_rate rate;
  bool shown = false;
  void ready(SDL_Window* window) {
    presented(!shown);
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
    else {
      rate.presented(SDL_GetTicks());
      if (ready_frames)
        ready(window.get());
    }
    co_return true;
  }
  bool readback(unsigned ready_frames, SDL_Window* window, auto bytes, const auto&,
                const model_stream&) {
    update_window(window, bytes);
    rate.presented(SDL_GetTicks());
    if (ready_frames)
      ready(window);
    return true;
  }
};
// 会话持有模型路径，窗口与实例保留到所有任务退出。
struct session {
  window_owner window;
  caors::string environment;
  window_output output;
  host h;
  std::atomic_bool stop_requested{};
  caors::string path;
  loop driver;
  caors::task<void> start(bool direct) {
    co_await next_tick();
    co_await render_scene(h, window, {}, direct, output, nullptr, path.c_str());
  }
  session(window_owner w, gpu::instance_desc desc, caors::string model, const char* env,
          bool direct)
      : window(std::move(w)), environment(env ? env : ""),
        h{get(gpu::create_instance({desc.presentation_sources, output.progress_hook()})),
          env ? environment.c_str() : nullptr},
        path(std::move(model)), driver(h, start(direct)) {}
};

} // namespace

SDL_AppResult SDL_AppInit(void** state, int argc, char** argv) {
  try {
    viewer::launch_options options{{width, height}, .45f, {}, {}};
    auto result = viewer::platform::configure(options, argc, argv);
    if (result != SDL_APP_CONTINUE)
      return result;
    const auto& [extent, exposure, model_path, environment, profile, cpu_profile] = options;
    const char* model = model_path.empty() ? nullptr : model_path.c_str();
    const char* env = environment.empty() ? nullptr : environment.c_str();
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
    auto current =
        std::make_unique<session>(std::move(window), desc, std::move(path), env, kind.ok());
    current->h.extent = extent;
    current->h.exposure = exposure;
    current->h.profile = profile;
    current->h.timing.enabled = cpu_profile;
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
    current.h.timing.resume();
    const bool deferred = !current.driver.quitting && current.output.defer_frame;
    if (!deferred && current.driver.tick())
      return SDL_APP_SUCCESS;
    const int drag = current.h.drag;
    const bool idle = !deferred && !current.driver.quitting && current.driver.app.waiting();
    current.output.schedule(current.output.shown, current.h.root, current.driver.quitting,
                            drag == 0 || drag == 1, idle);
    current.h.timing.pause(deferred || idle);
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
  if (owner && owner->h.timing.enabled)
    owner->output.report_wakeups();
  owner.reset();
  if (ImGui::GetCurrentContext())
    ImGui::DestroyContext();
  if (closed)
    std::puts("查看器已关闭");
}
