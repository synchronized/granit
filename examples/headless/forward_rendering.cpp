// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "host.h"
#include <caors/containers/vector.h>
#include <granit/integrations/caors/geometry_async.h>
#include <granit/integrations/caors/standard_async.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
#include <standard.h>

namespace {
using namespace sample;
namespace rd = granit::rendering;
namespace rg = granit::render_graph;
namespace m = caors::math;

caors::task<rd::object> triangle(gpu::device& d, const gpu::shader_library& lib) {
  const float vertices[][6] = {
      {-.7f, -.6f, 0, 0, 0, 1}, {.7f, -.6f, 0, 0, 0, 1}, {0, .7f, 0, 0, 0, 1}};
  rd::vertex_data streams[] = {{std::as_bytes(std::span{vertices}), sizeof(vertices[0])}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                  {1, 0, 12, rd::vertex_format::float3}};
  auto upload = get(rd::geometry_upload_request::begin(d, {3, streams, attrs}));
  auto geo = completed(co_await std::move(upload));
  rd::object obj;
  obj.levels = {{0, get(rd::mesh::create(d, geo))}};
  obj.bounds = m::sphere{{0, 0, 0}, 1};
  using surface = rd::standard_surface;
  rd::material_instance mat(get(surface::create(lib, rd::forward_inputs::basic)));
  check(surface::apply(mat, {.base_color = {1, .2f, .05f, 1}, .metallic = .2f, .roughness = .5f})
            .ok());
  auto pending = get(mat.prepare(d));
  auto ready = completed(co_await std::move(pending));
  get(mat.publish(d, std::move(ready)));
  obj.materials.push_back(get(mat.current(d)));
  co_return obj;
}

caors::task<void> render(gpu::device& d) {
  auto lib = get(gpu::shader_library::load_archive(standard_shaders::archive()));
  rd::object objects[] = {co_await triangle(d, lib)};
  auto source = get(rd::snapshot::create(objects));
  auto mapping = get(
      rd::post_request::begin(d, lib, rd::post_effect::tone_map, gpu::texture_format::rgba8_unorm));
  caors::vector<caors::vec3> sky(96, {.2f, .3f, .5f});
  rd::environment_request env(d, get(rd::environment_asset::bake(4, sky, 64)));
  auto tone = completed(co_await std::move(mapping));
  rd::environment_light light{completed(co_await std::move(env))};
  auto renderer = get(rd::forward_renderer::create(d, lib, tone, light));
  rd::forward_view_state state;
  rd::camera camera;
  camera.eye = {0, 0, 2};
  rd::view view;
  check(view.consume(source, camera, {128, 128}).ok());
  check(
      renderer
          .begin(d, state, {.scene_view = view, .shadows = {.resolution = 256, .cascade_count = 1}})
          .ok());
  auto recipe = completed(co_await state.wait());
  recipe.definition.add_texture_readback("readback", recipe.color);
  auto runtime = get(recipe.definition.instantiate(d));
  auto frame = get(runtime.build(d, {1, 1, 1, 128, 128, gpu::texture_format::rgba16_float}));
  rg::execution execution(std::move(frame.plan));
  get(execution.begin(d));
  while (!get(execution.poll(d)))
    co_await next_tick();
  co_await print_readback(get(execution.submit(d)));
}
}
int main() { return sample::run(render); }
