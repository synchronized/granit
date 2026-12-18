// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <granit/gpu/device.h>
#include <optional>
#include <thread>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace {
namespace gpu = granit::gpu;
#include "cases.h"

void check(bool ok, int line) {
  if (!ok) {
    std::printf("slang-failed line=%d\n", line);
    std::abort();
  }
}
#define CHECK_STEP(expr) check((expr), __LINE__)

struct sample {
  gpu::shader_code vs, fs;
  const char *vertex, *fragment;
  std::array<unsigned, 4> center;
};
const sample samples[] = {
    {vs_main, fs_main, "vs_main", "fs_main", {0, 255, 0, 255}},
    {opacityVS, ref_clip, "opacityVS", "ref_clip", {0, 0, 0, 0}},
    {opacityVS, ref_detail, "opacityVS", "ref_detail", {16, 64, 0, 255}},
    {opacityVS, colorFS_COLOR_PASS_DETAIL_1, "opacityVS", "colorFS", {64, 255, 0, 255}},
};

struct scenario {
  gpu::instance root = gpu::create_instance().value();
  gpu::device_request opening = root.request_device();
  std::optional<gpu::device> device;
  gpu::shader_module_request pending;
  gpu::texture_request image;
  gpu::pipeline_layout_request layout;
  gpu::texture_view_request view;
  gpu::graphics_pipeline_request pipeline;
  gpu::shader_module vs, fs;
  gpu::pipeline_layout bindings;
  gpu::texture texture;
  gpu::texture_view target;
  std::optional<gpu::readback> result;
  std::size_t index{}, current{};
  enum class phase {
    open,
    modules_ready,
    texture_ready,
    view_ready,
    layout_ready,
    vertex,
    fragment,
    draw,
    read,
    closing
  };
  phase state{};
  template <class T> bool take(gpu::request<T>& request, T& owner) {
    auto ready = request.try_take();
    if (!ready)
      return false;
    if (ready->failed())
      std::printf("phase=%d module=%zu sample=%zu issue=%d\n", int(state), index, current,
                  int(ready->error().issue));
    CHECK_STEP(ready->ok());
    owner = std::move(*ready).value();
    return true;
  }

  bool tick() {
    root.poll();
    switch (state) {
    case phase::open: {
      auto ready = opening.try_take();
      if (!ready)
        break;
      CHECK_STEP(ready->ok());
      device.emplace(std::move(*ready).value());
      pending = device->request_shader_module(modules[index]);
      state = phase::modules_ready;
      break;
    }
    case phase::modules_ready:
      if (!take(pending, vs))
        break;
      if (++index < std::size(modules)) {
        pending = device->request_shader_module(modules[index]);
        break;
      }
      std::printf("modules-ok %zu\n", index);
      image = device->request_texture(
          {8, 8, 1, 1, gpu::texture_format::rgba8_unorm,
           gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src});
      state = phase::texture_ready;
      break;
    case phase::texture_ready:
      if (!take(image, texture))
        break;
      view = device->request_texture_view(texture.ref());
      state = phase::view_ready;
      break;
    case phase::view_ready:
      if (!take(view, target))
        break;
      layout = device->request_pipeline_layout({});
      state = phase::layout_ready;
      break;
    case phase::layout_ready:
      if (!take(layout, bindings))
        break;
      pending = device->request_shader_module(samples[current].vs);
      state = phase::vertex;
      break;
    case phase::vertex:
      if (!take(pending, vs))
        break;
      pending = device->request_shader_module(samples[current].fs);
      state = phase::fragment;
      break;
    case phase::fragment:
      if (!take(pending, fs))
        break;
      pipeline = device->request_graphics_pipeline({bindings.ref(),
                                                    {vs.ref(), samples[current].vertex},
                                                    {fs.ref(), samples[current].fragment}});
      state = phase::draw;
      break;
    case phase::draw: {
      gpu::graphics_pipeline owner;
      if (!take(pipeline, owner))
        break;
      auto encoder = device->create_command_encoder().value();
      CHECK_STEP(encoder.begin_render_pass(target.ref()).ok());
      CHECK_STEP(encoder.draw(owner.ref(), 3).ok());
      CHECK_STEP(encoder.end_pass().ok());
      CHECK_STEP(encoder.read_texture(target.ref()).ok());
      auto cmd = std::move(encoder).finish().value();
      result = device->default_queue().submit(cmd).download;
      CHECK_STEP(result.has_value());
      state = phase::read;
      break;
    }
    case phase::read: {
      auto ready = result->status();
      if (!ready)
        break;
      CHECK_STEP(ready->ok());
      auto bytes = ready->value().bytes.view();
      CHECK_STEP(bytes.size() == 256);
      for (unsigned i = 0; i < 4; ++i) {
        CHECK_STEP(std::to_integer<unsigned>(bytes[144 + i]) == samples[current].center[i]);
        if (current == 0)
          CHECK_STEP(bytes[i] == std::byte{});
      }
      std::printf("pixels-ok %s\n", samples[current].fragment);
      result.reset();
      if (++current < std::size(samples)) {
        pending = device->request_shader_module(samples[current].vs);
        state = phase::vertex;
        break;
      }
      root.request_close();
      state = phase::closing;
      break;
    }
    case phase::closing:
      if (!root.close_status().drained())
        break;
      CHECK_STEP(root.close_status().error().ok());
      std::puts("slang-draw-ok");
      return true;
    }
    return false;
  }
};
} // namespace

int main() {
  static scenario app;
#ifdef __EMSCRIPTEN__
  emscripten_set_main_loop(
      [] {
        if (app.tick())
          emscripten_cancel_main_loop();
      },
      0, true);
#else
  auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (!app.tick()) {
    CHECK_STEP(std::chrono::steady_clock::now() < deadline);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
#endif
}
