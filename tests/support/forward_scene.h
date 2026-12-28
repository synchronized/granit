// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "shaders/library.h"
#include <array>
#include <granit/standard/forward/opaque.h>
#include <granit/standard/material/surface.h>
#include <optional>

namespace granit_tests {
namespace rd = granit::rendering;
namespace gpu = granit::gpu;

// 测试和原生基准共享同一组输入。调用方决定如何推进设备和处理超时。
enum class arrangement { grouped, alternating, mirrored };

template <class Advance>
rd::draw_list forward_scene(gpu::device& device, arrangement order, Advance advance) {
  auto pending =
      device.request_buffer({72, gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst});
  std::optional<gpu::buffer> buffer;
  advance([&] {
    auto ready = pending.try_take();
    if (!ready)
      return false;
    buffer.emplace(std::move(*ready).value());
    return true;
  });
  auto owner = rd::geometry_buffer::adopt(device, std::move(*buffer)).value();
  rd::vertex_stream streams[] = {{owner, 0, 24}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, gpu::vertex_format::float3},
                                  {1, 0, 12, gpu::vertex_format::float3}};
  auto geometry = rd::geometry::create(device, 3, streams, attrs).value();
  auto mesh = rd::mesh::create(device, geometry).value();
  auto schema =
      rd::standard_surface::create(portable::standard(), rd::forward_inputs::basic).value();
  auto publish = [&](float red) {
    rd::material_instance item(schema);
    rd::standard_surface::apply_full(item, {.base_color = {red, 1, 1, 1}},
                                     {.sidedness = rd::surface_sidedness::single_sided})
        .value();
    auto candidate = item.prepare(device).value();
    advance([&] { return candidate.poll(device).value(); });
    item.publish(device, std::move(candidate)).value();
    return item.current(device).value();
  };
  auto a = publish(0), b = publish(1);
  std::array<rd::object, 32> objects{};
  for (unsigned i = 0; i < objects.size(); ++i) {
    auto& object = objects[i];
    object.levels = {{0, mesh}};
    object.bounds = caors::math::sphere{{0, 0, 0}, 1};
    bool use_b = order == arrangement::grouped ? i >= objects.size() / 2
                                               : order == arrangement::alternating && i % 2;
    object.materials = {use_b ? b : a};
    if (order == arrangement::mirrored && i % 2)
      object.world[0][0] = -1;
  }
  rd::visibility camera;
  caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                               {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
  camera.consume(rd::snapshot::create(objects).value(), clip, {0, 0, 3}).value();
  return rd::draw_list::collect(device, camera).value();
}
} // namespace granit_tests
