// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../support/drive.h"
#include "command/timeline.h"
#include <caors/diagnostics/log_route.h>
#include <caors/platform/detection.h>
#include <cstdio>
#include <string_view>
#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#else
#include <thread>
#endif

namespace {
using namespace granit::gpu;
struct trace {
  unsigned visits{};
  unsigned retired{};
  unsigned destroyed{};
};

// 包装真实提交，只推迟读取完成证据，不伪造设备忙或完成。
struct tracked final : detail::execution {
  std::unique_ptr<detail::execution> native;
  trace& events;
  tracked(std::unique_ptr<detail::execution> work, trace& log)
      : native(std::move(work)), events(log) {}
  ~tracked() override {
    native.reset();
    ++events.destroyed;
  }
  detail::submission_evidence start(detail::native_task& task) noexcept override {
    return native->start(task);
  }
  detail::evidence inspect() noexcept override {
    ++events.visits;
#if !CAORS_PLATFORM_WEB
    if (events.visits <= 3)
      return {};
#endif
    return native->inspect();
  }
  void retire() noexcept override {
    native->retire();
    ++events.retired;
  }
};
struct loss_log final : caors::log_sink {
  unsigned count{}, submissions{};
  void write(const caors::log_record& entry) override {
    if (entry.channel != "granit.gpu" || !entry.context.trace || !entry.context.span)
      return;
    if (entry.source == "device_lost")
      ++count;
    if (entry.source == "submission_lost")
      ++submissions;
  }
};
struct host {
  std::shared_ptr<loss_log> logs = std::make_shared<loss_log>();
  std::shared_ptr<caors::log_route> route = std::make_shared<caors::log_route>(logs);
  trace events;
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
      if (!command || !*command)
        return 7;
      *command = std::make_unique<tracked>(std::move(*command), events);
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
    if (!inject && events.visits <= 3) {
      if (observed->status() || events.retired || events.destroyed ||
          root.close_status().drained() ||
          gpu->close_status().blocked_on() != close_blocker::execution)
        return 8;
      if (events.visits == 3)
        std::puts("hold-progress");
      return -1;
    }
    if (inject && !released) {
      auto snapshot = gpu->close_status();
      if (!snapshot.device_lost())
        return -1;
      if (events.retired || events.destroyed || snapshot.drained() ||
          snapshot.blocked_on() != close_blocker::safety || !observed->status() ||
          !observed->status()->failed())
        return 6;
      root.request_close();
      released = true;
      std::puts("release-progress");
    }
    if (!root.close_status().drained())
      return -1;
    if (events.retired != 1 || events.destroyed != 1 || !gpu->close_status().drained())
      return 9;
    if (!route->close() || logs->count != unsigned(inject) || logs->submissions != unsigned(inject))
      return 10;
    caors::set_default_log_route({});
    std::puts("retired-and-drained");
    auto done = observed->status();
    if (!done || done->failed() != inject || root.close_status().error().failed() != inject ||
        root.close_status().device_lost() != inject)
      return 4;
    gpu.reset();
    if (observed->status()->failed() != inject)
      return 5;
#if !CAORS_PLATFORM_WEB
    std::puts("gpu-live-ok");
#endif
    return 0;
  }
};
}
int main(int argc, char** argv) {
  static host app;
  caors::set_default_log_route(app.route);
  app.inject = argc > 2;
  app.close_first = app.inject && std::string_view(argv[2]) == "close-first";
#if CAORS_PLATFORM_WEB
  emscripten_set_main_loop(
      [] {
        auto result = app.tick();
        if (result >= 0) {
          emscripten_cancel_main_loop();
          if (result)
            std::printf("error:%d\n", result);
          else
            std::puts("gpu-live-ok");
        }
      },
      100, true);
#else
  int result = -1;
  if (!granit::test::drive([&] { return (result = app.tick()) >= 0; }, std::chrono::seconds(40))) {
    std::fprintf(stderr, "生产者推进超时 released=%d\n", int(app.released));
    return 1;
  }
  return result;
#endif
}
