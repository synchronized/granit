// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/check.h"
#include <SDL3/SDL.h>
#include <caors/platform/detection.h>
#include <cstdio>
#include <string>
#include <string_view>
#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#include <emscripten/eventloop.h>
#else
#include <CLI/CLI.hpp>
#include <cmath>
#include <stdexcept>
#endif

namespace viewer {
struct launch_options {
  granit::gpu::pixel_extent extent;
  float exposure = .45f;
  std::string model_path, environment;
  bool profile{}, cpu_profile{};
};

#if CAORS_PLATFORM_WEB
struct platform {
  static SDL_AppResult configure(launch_options& options, int argc, char** argv) {
    while (argc > 1) {
      const std::string_view flag(argv[1]);
      if (flag == "--gpu-profile")
        options.profile = true;
      else if (flag == "--cpu-profile")
        options.cpu_profile = true;
      else
        break;
      --argc;
      ++argv;
    }
    if (argc > 1)
      options.model_path = argv[1];
#ifdef GRANIT_VIEWER_HDR
    options.environment = "/sky.hdr";
#else
    if (argc > 2)
      options.environment = argv[2];
#endif
    granit_examples::check(SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "250"));
    return SDL_APP_CONTINUE;
  }
  void progress(SDL_Window*, const char* message) { std::puts(message); }
  void textures_ready(std::uint64_t mip_us) {
    std::printf("mip-us %llu\n", static_cast<unsigned long long>(mip_us));
  }
  void presented(bool first) {
    frame_presented = true;
    if (first) {
      // SDL 在下一轮才应用回调频率提示。现在就切换，避免把加载定时器当作首次刷新。
      granit_examples::check(emscripten_set_main_loop_timing(EM_TIMING_RAF, 1) == 0);
      watching = SDL_AddEventWatch(on_input, this);
      first_refresh = true;
    }
  }
  bool frame_presented = false;
  double deadline = 0;
  bool immediate = false;
  bool defer_frame = false;
  unsigned spins{};
  int timer{};
  unsigned sleeps{}, fallbacks{};
  bool watching{}, first_refresh{}, waiting_input{};
  static constexpr int input_wait_ms = 6;
  double last_motion = -1, previous_motion = -1;

  // SDL 入队时只唤醒主循环。相机仍由下一次 SDL_AppEvent 更新。
  static bool SDLCALL on_input(void* data, SDL_Event* event) {
    if (!SDL_IsMainThread())
      return true;
    auto& self = *static_cast<platform*>(data);
    if (event->type == SDL_EVENT_MOUSE_MOTION) {
      self.previous_motion = self.last_motion;
      self.last_motion = emscripten_get_now();
    }
    if (self.waiting_input &&
        (event->type == SDL_EVENT_MOUSE_MOTION || event->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
         event->type == SDL_EVENT_MOUSE_BUTTON_UP || event->type == SDL_EVENT_MOUSE_WHEEL ||
         event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_QUIT))
      self.wake();
    return true;
  }
  ~platform() {
    if (watching)
      SDL_RemoveEventWatch(on_input, this);
    if (timer)
      emscripten_clear_timeout(timer);
  }
  // 恢复只排入一次后续迭代。浏览器主线程串行交付，后续通知只重置计数。
  void wake() noexcept {
    spins = 0;
    if (timer) {
      waiting_input = false;
      emscripten_clear_timeout(timer);
      timer = 0;
      emscripten_resume_main_loop();
    }
  }
  granit::gpu::progress_callback progress_hook() {
    return {this, [](void* data) noexcept {
              auto& self = *static_cast<platform*>(data);
              if (!self.waiting_input)
                self.wake();
            }};
  }
  void schedule(bool shown, const granit::gpu::instance& root, bool closing, bool rotating,
                bool idle) {
    if (!shown)
      return;
    // 呈现后交还刷新回调。设备通知可能需要很多次很短的推进，按实际经过时间让出。
    const double now = emscripten_get_now();
    if (!immediate)
      deadline = now + 32;
    const bool next = !frame_presented && now < deadline;
    // 呈现后的刷新回调先让同轮输入送达，再用即时回调采集相机。
    // 耗尽预算后恢复的是在途帧，直接推进即可。
    const bool refresh = defer_frame;
    defer_frame = frame_presented;
    frame_presented = false;
    if (next != immediate) {
      granit_examples::check(
          emscripten_set_main_loop_timing(next ? EM_TIMING_SETIMMEDIATE : EM_TIMING_RAF, 1) == 0);
      immediate = next;
    }
    if (refresh && next && !closing && watching) {
      // 首次就绪或连续旋转时，给稍晚到达的移动留出时间。已有新输入和停拖时直接推进。
      const double age = now - last_motion;
      // 稀疏拖动只在预计下一次移动落入兜底窗口时等待，避免刚收到输入又空等。
      const double interval = last_motion - previous_motion;
      const bool sparse = previous_motion >= 0 && interval >= 25;
      const bool due =
          sparse ? age >= 25 && interval <= 50 && age <= interval && interval - age <= input_wait_ms
                 : age > 8 && age < 25;
      const bool expect_motion = (first_refresh && last_motion < 0) || (rotating && due);
      first_refresh = false;
      if (expect_motion) {
        pause(true);
        return;
      }
    }
    if (!next || closing || !root.pending_wakeup()) {
      spins = 0;
      return;
    }
    // 执行器空闲时更早让出主线程。通知未覆盖的操作仍由超时继续推进。
    if (++spins < (idle ? 2u : 8u))
      return;
    pause(false);
  }
  void pause(bool input) {
    spins = 0;
    timer = emscripten_set_timeout(
        [](void* data) {
          auto& self = *static_cast<platform*>(data);
          self.timer = 0;
          if (!self.waiting_input)
            ++self.fallbacks;
          self.waiting_input = false;
          emscripten_resume_main_loop();
        },
        input ? input_wait_ms : 8, this);
    if (timer) {
      waiting_input = input;
      if (!input)
        ++sleeps;
      emscripten_pause_main_loop();
    }
  }
  void report_wakeups() const { std::printf("cpu-wake %u %u\n", sleeps, fallbacks); }
};
#else
struct platform {
  static SDL_AppResult configure(launch_options& options, int argc, char** argv) {
    auto& [extent, exposure, model_path, environment, profile, cpu_profile] = options;
    CLI::App app{"Granit 模型查看器"};
    app.add_flag("--cpu-profile", cpu_profile, "输出各帧阶段的回调内外耗时");
    app.add_flag("--gpu-profile", profile, "输出渲染通道 GPU 时间戳");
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
    granit_examples::check(SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "1000"));
    return SDL_APP_CONTINUE;
  }
  void progress(SDL_Window* window, const char* message) { SDL_SetWindowTitle(window, message); }
  void textures_ready(std::uint64_t) {}
  void presented(bool) {}
  static constexpr bool defer_frame = false;
  granit::gpu::progress_callback progress_hook() { return {}; }
  void schedule(bool, const granit::gpu::instance&, bool, bool, bool) {}
  void report_wakeups() const {}
};
#endif
} // namespace viewer
