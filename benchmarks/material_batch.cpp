// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../tests/support/shaders/library.h"
#include "samples.h"
#include <caors/platform/detection.h>
#include <granit/standard/material/surface.h>
#include <optional>
#include <string>
#include <vector>
#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#else
#include <thread>
#endif

namespace {
using namespace granit_bench;
namespace gpu = granit::gpu;
namespace rd = granit::rendering;
using surface = rd::standard_surface;
constexpr unsigned size = 64;
constexpr std::array scenarios{"shared", "distinct", "rebuild", "partial"};

struct workload {
  gpu::instance root = gpu::create_instance().value();
  gpu::device_request opening = root.request_device({});
  std::optional<gpu::device> device;
  std::array<gpu::texture, 2> textures;
  std::array<gpu::texture_view, 2> views;
  gpu::sampler sampler;
  std::optional<gpu::texture_request> creating;
  std::optional<gpu::texture_view_request> viewing;
  std::optional<gpu::sampler_request> filtering;
  std::vector<rd::material_instance> instances;
  std::vector<rd::material> previous;
  std::vector<rd::prepared_material> pending;
  std::array<bool, size> published{};
  unsigned image_index{}, scenario{}, iteration{}, changed{};
  clock_type::time_point start, deadline = clock_type::now() + std::chrono::seconds(30);
  samples prepare, total;
  bool closing{};

  // 仅验证绑定，不采样。视图和采样器由场景持有到最后一批发布完成。
  bool setup() {
    if (!device) {
      auto d = opening.try_take();
      if (!d)
        return false;
      device.emplace(std::move(*d).value());
      filtering.emplace(device->request_sampler());
    }
    for (unsigned i = 0; i < 2; ++i) {
      if (!views[i].empty())
        continue;
      if (textures[i].empty()) {
        if (!creating)
          creating.emplace(device->request_texture(
              {1, 1, 1, 1, gpu::texture_format::rgba8_unorm, gpu::texture_usage::sampled}));
        auto t = creating->try_take();
        if (!t)
          return false;
        textures[i] = std::move(*t).value();
        creating.reset();
        viewing.emplace(device->request_texture_view(textures[i].ref()));
      }
      if (viewing) {
        auto v = viewing->try_take();
        if (!v)
          return false;
        views[i] = std::move(*v).value();
        viewing.reset();
      }
    }
    auto s = filtering->try_take();
    if (!s)
      return false;
    sampler = std::move(*s).value();
    auto schema = surface::create(portable::standard(), rd::forward_inputs::mapped).value();
    previous.reserve(size);
    pending.reserve(size);
    instances.reserve(size);
    for (unsigned i = 0; i < size; ++i) {
      instances.emplace_back(schema);
      update(i, 0);
    }
    return true;
  }

  void update(unsigned index, unsigned image) {
    rd::surface_map a{views[0].ref(), sampler.ref()}, b{views[image].ref(), sampler.ref()};
    VERIFY(surface::apply_full(*device, instances[index], {}, {b, a, a, a, a}, {}).ok());
  }

  void begin() {
    // 两组换图输入完全相同。初始化和编辑不计入准备时间。
    if (scenario >= 2) {
      image_index ^= 1;
      for (unsigned i = 0; i < 4; ++i)
        update(i, image_index);
    }
    constexpr std::array<unsigned, 4> batch_sizes{1, size, size, 4};
    unsigned n = previous.empty() ? size : batch_sizes[scenario];
    start = clock_type::now();
    for (unsigned i = 0; i < n; ++i)
      pending.emplace_back(instances[i].prepare(*device).value());
    if (!previous.empty())
      prepare.add(iteration, start, clock_type::now());
  }

  bool tick() {
    VERIFY(clock_type::now() < deadline);
    root.poll();
    if (closing) {
      if (!root.close_status().drained())
        return false;
      VERIFY(root.close_status().error().ok() && device->close_status().drained());
      std::puts("material-batch-ok");
      return true;
    }
    if (instances.empty() && !setup())
      return false;
    if (pending.empty())
      begin();
    // 一轮推进全部候选，避免在浏览器逐实例等待下一次事件循环。
    bool waiting = false;
    for (unsigned i = 0; i < pending.size(); ++i) {
      if (published[i])
        continue;
      auto result = instances[i].try_publish(*device, pending[i]);
      if (!result) {
        waiting = true;
        continue;
      }
      VERIFY(result->ok());
      published[i] = true;
    }
    if (waiting)
      return false;
    auto end = clock_type::now();
    deadline = end + std::chrono::seconds(30);
    bool cold = previous.empty();
    if (cold)
      std::printf("batch.initial_us=%.3f\n",
                  std::chrono::duration<double, std::micro>(end - start).count());
    else
      total.add(iteration, start, end);
    for (unsigned i = 0; i < size; ++i) {
      auto next = instances[i].current(*device).value();
      VERIFY(next.revision() == instances[i].revision());
      if (cold)
        previous.push_back(next);
      else {
        VERIFY(device->contains(previous[i].group()));
        VERIFY(next.revision() == previous[i].revision() + (scenario >= 2 && i < 4 ? 1u : 0u));
        if (!published[i])
          VERIFY(next.group() == previous[i].group());
        if (iteration >= warmup)
          changed += next.group() != previous[i].group();
        previous[i] = next;
      }
    }
    pending.clear();
    published.fill(false);
    if (cold || ++iteration < warmup + count)
      return false;
    auto name = std::string("batch.") + scenarios[scenario];
    prepare.report((name + ".prepare").c_str());
    total.report((name + ".to_publish").c_str());
    std::printf("%s changed_groups=%u\n", name.c_str(), changed);
    iteration = changed = 0;
    if (++scenario == scenarios.size()) {
      previous.clear();
      instances.clear();
      sampler.reset();
      views = {};
      textures = {};
      closing = true;
      root.request_close();
    }
    return false;
  }
};
}

int main() {
  std::printf("config=%s\n", GRANIT_BENCH_CONFIG);
#if CAORS_PLATFORM_WEB
  static workload job;
  emscripten_set_main_loop(
      [] {
        if (job.tick())
          emscripten_cancel_main_loop();
      },
      1000, true);
#else
  workload job;
  while (!job.tick())
    std::this_thread::yield();
#endif
}
