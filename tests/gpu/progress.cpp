// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "timeline.h"
#include <cstdio>
#include <string_view>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <thread>
#endif

namespace {
using namespace granit::gpu;
struct host {
  instance root = create_instance().value();
  device_request opening = root.request_device();
  std::optional<device> gpu;
  std::optional<submission> observed;
  bool inject{};
  bool close_first{};
  bool released{};
  int tick() {
    root.poll();
    if (!gpu) {
      auto result = opening.try_take();
      if (!result)
        return -1;
      if (result->failed())
        return 1;
      gpu.emplace(std::move(*result).value());
      auto target = gpu->default_queue();
      auto command = detail::make_probe();
      auto submitted = detail::timeline::submit(target, command);
      if (!submitted.observer || command)
        return 2;
      observed = submitted.observer;
      if (observed->status() || target.reached(observed->point()).value())
        return 3;
      if (inject)
        std::puts("inject-loss");
      if (!inject || close_first)
        root.request_close();
      return -1;
    }
    if (inject && !released) {
      auto snapshot = gpu->close_status();
      if (!snapshot.device_lost())
        return -1;
      if (snapshot.drained() || snapshot.blocked_on() != close_blocker::safety ||
          !observed->status() || !observed->status()->failed())
        return 6;
      root.request_close();
      released = true;
      std::puts("release-progress");
    }
    if (!root.close_status().drained())
      return -1;
    auto done = observed->status();
    if (!done || done->failed() != inject || root.close_status().error().failed() != inject ||
        root.close_status().device_lost() != inject)
      return 4;
    gpu.reset();
    if (observed->status()->failed() != inject)
      return 5;
    std::puts("gpu-live-ok");
    return 0;
  }
};
}
int main(int argc, char** argv) {
  static host app;
  app.inject = argc > 2;
  app.close_first = app.inject && std::string_view(argv[2]) == "close-first";
#ifdef __EMSCRIPTEN__
  emscripten_set_main_loop(
      [] {
        auto result = app.tick();
        if (result >= 0) {
          emscripten_cancel_main_loop();
          if (result)
            std::printf("error:%d\n", result);
        }
      },
      0, true);
#else
  for (;;) {
    auto result = app.tick();
    if (result >= 0)
      return result;
    std::this_thread::yield();
  }
#endif
}
