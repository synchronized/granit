// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "host.h"
#include <caors/math/projection.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
#include <standard.h>

namespace {
using namespace sample;
namespace rd = granit::rendering;
namespace rg = granit::render_graph;
namespace m = caors::math;

// 在标准管线末尾追加一个自定义回读通道。
struct download {
  rd::key<rg::version> input;
  rd::readiness prepare(const rd::feature_input& ctx) const {
    return ctx.inputs.get(input) ? rd::readiness::ready : rd::readiness::missing_input;
  }
  bool build(const rd::feature_input& ctx, rd::blackboard&, rg::builder& graph) const {
    auto src = *ctx.inputs.get(input);
    auto read = get(graph.add_pass("readback"));
    return graph.read(read, src).ok() && graph.side_effect(read).ok() &&
           graph.record(read, src, [](const auto& v, rg::recorder& r) { r.read_texture(v); }).ok();
  }
};

rd::object triangle(host& h, gpu::device& d, const gpu::shader_library& lib) {
  const float vertices[][6] = {
      {-.7f, -.6f, 0, 0, 0, 1}, {.7f, -.6f, 0, 0, 0, 1}, {0, .7f, 0, 0, 0, 1}};
  auto req =
      d.request_buffer({sizeof(vertices), gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst});
  auto buffer = get(rd::geometry_buffer::adopt(d, h.wait([&] { return req.try_take(); })));
  auto encoder = get(d.create_command_encoder());
  check(encoder.upload_buffer(buffer.ref(), 0, std::as_bytes(std::span{vertices})).ok());
  auto commands = get(std::move(encoder).finish());
  auto receipt = d.default_queue().submit(commands);
  check(receipt.status == gpu::submit_status::accepted && receipt.observer);
  h.wait([&] { return receipt.observer->status(); });
  rd::vertex_stream stream[] = {{buffer, 0, sizeof(vertices[0])}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                  {1, 0, 12, rd::vertex_format::float3}};
  rd::primitive parts[] = {{get(rd::geometry::create(d, 3, stream, attrs)), 0, 3, 0}};
  rd::object obj;
  obj.levels = {{0, get(rd::mesh::create(d, parts, 1))}};
  obj.bounds = m::sphere{{0, 0, 0}, 1};
  using surface = rd::standard_surface;
  rd::material_instance mat(get(surface::create(lib, "unlit")));
  rd::parameter_edit edits[] = {{surface::base_color, caors::vec4{1, .2f, .05f, 1}},
                                {surface::emission_metallic, caors::vec4{0, 0, 0, .2f}},
                                {surface::surface_factors, caors::vec4{.5f, 1, 1, .5f}}};
  check(mat.edit(edits).ok());
  auto pending = get(mat.prepare(d));
  h.finish([&] { return pending.poll(d); });
  check(mat.publish(d, std::move(pending)).ok());
  obj.materials.push_back(get(mat.current(d)));
  return obj;
}

void render(host& h, gpu::device& d) {
  auto lib = get(gpu::shader_library::load_encoded(standard_shaders::stages));
  rd::scene world(1);
  rd::object objects[] = {triangle(h, d, lib)};
  check(world.replace({1, 0}, objects).ok());
  auto source = get(world.publish());
  auto mapping = get(
      rd::post_request::begin(d, lib, rd::post_effect::tone_map, gpu::texture_format::rgba8_unorm));
  std::vector<caors::vec3> sky(96, {.2f, .3f, .5f});
  rd::environment_request env(d, get(rd::environment_asset::bake(4, sky, 64)));
  auto tone = h.wait([&] { return mapping.try_take(d); });
  rd::environment_light light{h.wait([&] { return env.try_take(d); })};
  auto renderer = get(rd::forward_renderer::create(d, lib, tone, light));
  rd::forward_view_state state;
  rd::shadow_camera camera;
  camera.eye = {0, 0, 2};
  auto vp = m::perspective_rh_zo(camera.vertical_fov, camera.aspect, camera.near_distance,
                                 camera.far_distance) *
            m::look_at_rh(camera.eye, caors::vec3{}, camera.up);
  rd::view view;
  check(view.consume(source, m::extract_frustum<m::clip_depth::zero_to_one>(vp), camera.eye).ok());
  check(renderer
            .begin(d, state,
                   {.visible = view,
                    .camera = camera,
                    .view_projection = vp,
                    .shadows = {.resolution = 256, .cascade_count = 1}})
            .ok());
  auto recipe = h.wait([&] { return state.try_take(d); });
  recipe.definition.add(rd::requirement::required,
                        [key = recipe.color](const auto&) { return download{key}; });
  auto runtime = get(recipe.definition.instantiate(d));
  auto frame = get(runtime.build(d, {1, 1, 1, 128, 128, gpu::texture_format::rgba16_float}));
  rg::execution execution(std::move(frame.plan));
  check(execution.begin(d).ok());
  h.finish([&] { return execution.poll(d); });
  h.submit(get(execution.submit(d)));
}
}
int main() { return sample::run(render); }
