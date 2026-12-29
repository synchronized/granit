// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/desktop_wait.h"
#include <SDL3/SDL.h>
#include <caors/platform/detection.h>
#include <cstdio>
#include <string>
#include <string_view>
#if CAORS_PLATFORM_WEB
#include <emscripten.h>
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
    steps = 0;
    if (first)
      granit_examples::check(SDL_SetHint(SDL_HINT_MAIN_CALLBACK_RATE, "0"));
  }
  unsigned steps = 0;
  double started = 0;
  bool immediate = false;
  void schedule(bool shown) {
    if (!shown)
      return;
    // 一帧需要多轮设备通知。每轮仍返回浏览器，呈现后或连续等待过久时让出到下一次刷新。
    // 即时回调可能在几毫秒内就跑完几十轮。按经过时间让出，另设轮数上限。
    const double now = emscripten_get_now();
    if (steps == 1)
      started = now;
    const bool next = steps != 0 && steps < 512 && now - started < 32;
    if (next != immediate) {
      granit_examples::check(
          emscripten_set_main_loop_timing(next ? EM_TIMING_SETIMMEDIATE : EM_TIMING_RAF, 1) == 0);
      immediate = next;
    }
    steps = next ? steps + 1 : 1;
  }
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
  void schedule(bool) {}
};
#endif
} // namespace viewer
