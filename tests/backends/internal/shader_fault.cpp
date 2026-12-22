// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../support/drive.h"
#include "../../support/shaders/library.h"
#include <caors/diagnostics/log_route.h>
#include <caors/platform/detection.h>
#include <cstdio>
#include <cstdlib>
#include <granit/gpu/device.h>
#include <optional>
#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#endif

namespace {
using namespace granit::gpu;

[[noreturn]] void fail(const char* message) {
  std::fprintf(stderr, "%s\n", message);
  std::abort();
}

// 故障输入与有效模块并发请求，防止异步诊断串到相邻请求。
struct shader_log final : caors::log_sink {
  unsigned count{};
  void write(const caors::log_record& entry) override {
    if (entry.channel == "granit.gpu" && entry.source == "invalid_shader" &&
        entry.category == entry.channel && entry.level == caors::log_level::error &&
        entry.context.trace && entry.context.span)
      ++count;
  }
};
struct probe {
  std::shared_ptr<shader_log> logs = std::make_shared<shader_log>();
  std::shared_ptr<caors::log_route> route = std::make_shared<caors::log_route>(logs);
  probe() { caors::set_default_log_route(route); }
  instance root = create_instance().value();
  device_request opening = root.request_device();
  std::optional<device> gpu;
  shader_module_request bad, good;
  enum class phase { opening, diagnostic, valid, closing } step{};

  bool tick() {
    root.poll();
    switch (step) {
    case phase::opening: {
      auto result = opening.try_take();
      if (!result)
        return false;
      if (result->failed())
        fail("无法打开测试设备");
      gpu.emplace(std::move(*result).value());
      auto program = portable::program("empty");
      auto code = program->compute->code;
      if (code.format() == shader_format::wgsl) {
        bad = gpu->request_shader_module(
            shader_code::from_native<shader_format::wgsl>("@compute fn broken( {"));
      } else {
        if (code.count() <= 6)
          fail("测试制品不足以构造截断输入");
        bad = gpu->request_shader_module(shader_code::from_native<shader_format::spirv>(
            {static_cast<const std::uint32_t*>(code.data()), 6}));
      }
      good = gpu->request_shader_module(code);
      step = phase::diagnostic;
      return false;
    }
    case phase::diagnostic: {
      auto result = bad.try_take();
      if (!result)
        return false;
      if (!result->failed() || result->error().stage != request_stage::shader_module ||
          result->error().issue != request_issue::invalid_shader)
        fail("错误模块未返回预期的 invalid_shader");
      if (target_shader_format() == shader_format::wgsl &&
          (result->error().line != 1 || !result->error().column))
        fail("WGSL 诊断缺少正确的行列号");
      step = phase::valid;
      return false;
    }
    case phase::valid: {
      auto result = good.try_take();
      if (!result)
        return false;
      if (result->failed())
        fail("相邻有效模块请求失败");
      result->value().reset();
      root.request_close();
      step = phase::closing;
      return false;
    }
    case phase::closing:
      if (!root.close_status().drained())
        return false;
      if (root.close_status().error().failed())
        fail("着色器错误影响了设备关闭");
      if (logs->count != 1 || !route->close())
        fail("错误模块未产生唯一的结构化诊断");
      caors::set_default_log_route({});
      std::puts("shader-log-ok");
      return true;
    }
    std::abort();
  }
};
}

int main() {
  static probe app;
#if CAORS_PLATFORM_WEB
  emscripten_set_main_loop(
      [] {
        if (app.tick()) {
          emscripten_cancel_main_loop();
          std::puts("gpu-live-ok");
        }
      },
      0, true);
#else
  return granit::test::drive([] { return app.tick(); }, std::chrono::seconds(40)) ? 0 : 1;
#endif
}
