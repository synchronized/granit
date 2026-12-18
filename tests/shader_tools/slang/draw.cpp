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
    std::fflush(stdout);
    std::abort();
  }
}
#define CHECK_STEP(expr) check((expr), __LINE__)

struct sample {
  gpu::shader_code vs, fs;
  const char *vertex, *fragment;
  std::array<unsigned, 4> center;
  float cutoff{};
  bool measure_depth{};
};
const sample samples[] = {
    {vs_main, fs_main, "vs_main", "fs_main", {0, 255, 0, 255}},
    {opacityVS, ref_clip, "opacityVS", "ref_clip", {0, 0, 0, 0}},
    {opacityVS, ref_detail, "opacityVS", "ref_detail", {16, 64, 0, 255}},
    {
        opacityVS,
        colorFS_COLOR_PASS_DETAIL_1,
        "opacityVS",
        "colorFS",
        {64, 255, 0, 255},
    },
    {opacityVS,
     colorFS_COLOR_PASS_ALPHA_TEST_DETAIL_0,
     "opacityVS",
     "colorFS",
     {0, 255, 0, 255},
     0.25f},
    {opacityVS, colorFS_COLOR_PASS_ALPHA_TEST_DETAIL_0, "opacityVS", "colorFS", {}, 0.5f},
    {opacityVS,
     depthFS_DEPTH_PASS_ALPHA_TEST,
     "opacityVS",
     "depthFS",
     {64, 255, 0, 255},
     0.25f,
     true},
    {opacityVS, depthFS_DEPTH_PASS_ALPHA_TEST, "opacityVS", "depthFS", {}, 0.5f, true},
    {opacityVS,
     shadowFS_SHADOW_PASS_ALPHA_TEST,
     "opacityVS",
     "shadowFS",
     {64, 255, 0, 255},
     0.25f,
     true},
    {opacityVS, shadowFS_SHADOW_PASS_ALPHA_TEST, "opacityVS", "shadowFS", {}, 0.5f, true},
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
  gpu::buffer_request buffer;
  gpu::bind_group_layout_request fields;
  gpu::bind_group_request group;
  gpu::buffer threshold;
  gpu::buffer camera, objects, vertices;
  unsigned instances = 1;
  bool short_layout = true;
  bool original{};
  unsigned update{};
  gpu::bind_group_layout empty_layout, object_layout;
  gpu::bind_group empty_group, object_group;
  gpu::bind_group_layout schema;
  gpu::bind_group material;
  gpu::pipeline_layout leaf_layout;
  gpu::graphics_pipeline measure, owner;
  gpu::shader_module marker;
  bool measuring{};
  gpu::texture depth;
  gpu::texture_view depth_view;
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
    depth_ready,
    depth_view_ready,
    buffer_ready,
    schema_ready,
    group_ready,
    leaf_ready,
    marker_ready,
    measure_ready,
    vertex,
    fragment,
    draw,
    record,
    read,
    mesh_camera,
    mesh_objects,
    mesh_vertices,
    mesh_fields,
    mesh_schema,
    mesh_group,
    empty_schema,
    empty_inputs,
    object_schema,
    object_inputs,
    mesh_layout,
    mesh_vertex,
    mesh_fragment,
    mesh_pipeline,
    mesh_read,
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
      image = device->request_texture(
          {8, 8, 1, 1, gpu::texture_format::depth32_float, gpu::texture_usage::render_attachment});
      state = phase::depth_ready;
      break;
    case phase::depth_ready:
      if (!take(image, depth))
        break;
      view = device->request_texture_view(depth.ref());
      state = phase::depth_view_ready;
      break;
    case phase::depth_view_ready:
      if (!take(view, depth_view))
        break;
      buffer =
          device->request_buffer({16, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
      state = phase::buffer_ready;
      break;
    case phase::buffer_ready: {
      if (!take(buffer, threshold))
        break;
      const gpu::binding_layout field{0, gpu::binding_kind::uniform_buffer,
                                      gpu::shader_stage::fragment, 16};
      fields = device->request_bind_group_layout({&field, 1});
      state = phase::schema_ready;
      break;
    }
    case phase::schema_ready: {
      if (!take(fields, schema))
        break;
      const gpu::binding input{0, threshold.ref(), 0, 16};
      group = device->request_bind_group(schema.ref(), {&input, 1});
      state = phase::group_ready;
      break;
    }
    case phase::group_ready: {
      if (!take(group, material))
        break;
      auto ref = schema.ref();
      layout = device->request_pipeline_layout({&ref, 1});
      state = phase::leaf_ready;
      break;
    }
    case phase::leaf_ready:
      if (!take(layout, leaf_layout))
        break;
      pending = device->request_shader_module(colorFS_COLOR_PASS_DETAIL_1);
      state = phase::marker_ready;
      break;
    case phase::marker_ready:
      if (!take(pending, marker))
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
      {
        const auto& item = samples[current];
        gpu::graphics_pipeline_desc desc{item.cutoff ? leaf_layout.ref() : bindings.ref(),
                                         {vs.ref(), item.vertex},
                                         {fs.ref(), item.fragment}};
        if (item.measure_depth) {
          desc.color = gpu::texture_format::none;
          desc.depth = {gpu::compare_mode::less, true};
        }
        pipeline = device->request_graphics_pipeline(desc);
      }
      state = phase::draw;
      break;
    case phase::draw:
      if (!take(pipeline, owner))
        break;
      if (samples[current].measure_depth && !measuring) {
        // 等深测试把实际写入的深度转换为可回读的颜色。
        gpu::graphics_pipeline_desc desc{
            bindings.ref(), {vs.ref(), "opacityVS"}, {marker.ref(), "colorFS"}};
        desc.depth = {gpu::compare_mode::equal, false};
        pipeline = device->request_graphics_pipeline(desc);
        state = phase::measure_ready;
        break;
      }
      state = phase::record;
      break;
    case phase::measure_ready:
      if (!take(pipeline, measure))
        break;
      measuring = true;
      state = phase::record;
      break;
    case phase::record: {
      const auto& item = samples[current];
      auto encoder = device->create_command_encoder().value();
      gpu::bind_group_ref input{};
      gpu::depth_attachment attachment{};
      if (item.cutoff) {
        const std::array<float, 4> data{item.cutoff};
        CHECK_STEP(encoder.upload_buffer(threshold.ref(), 0, std::as_bytes(std::span(data))).ok());
        input = material.ref();
      }
      if (item.measure_depth) {
        attachment.view = depth_view.ref();
        CHECK_STEP(encoder.begin_depth_pass(attachment, input).ok());
      } else {
        CHECK_STEP(
            encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, input).ok());
      }
      CHECK_STEP(encoder.draw(owner.ref(), 3).ok());
      CHECK_STEP(encoder.end_pass().ok());
      if (item.measure_depth) {
        attachment.load = gpu::attachment_load::load;
        CHECK_STEP(
            encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, {}, attachment)
                .ok());
        CHECK_STEP(encoder.draw(measure.ref(), 3).ok());
        CHECK_STEP(encoder.end_pass().ok());
      }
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
      std::printf("pixels-ok %s cutoff=%.2f sample=%zu\n", samples[current].fragment,
                  samples[current].cutoff, current);
      result.reset();
      if (++current < std::size(samples)) {
        pending = device->request_shader_module(samples[current].vs);
        state = phase::vertex;
        break;
      }
      buffer =
          device->request_buffer({64, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
      state = phase::mesh_camera;
      break;
    }
    case phase::mesh_camera:
      if (!take(buffer, camera))
        break;
      buffer =
          device->request_buffer({160, gpu::buffer_usage::storage | gpu::buffer_usage::copy_dst});
      state = phase::mesh_objects;
      break;
    case phase::mesh_objects:
      if (!take(buffer, objects))
        break;
      buffer =
          device->request_buffer({60, gpu::buffer_usage::vertex | gpu::buffer_usage::copy_dst});
      state = phase::mesh_vertices;
      break;
    case phase::mesh_vertices: {
      if (!take(buffer, vertices))
        break;
      state = phase::mesh_fields;
      break;
    }
    case phase::mesh_fields: {
      // 先声明不足一条记录的最小尺寸，实际缓冲区仍有两条。管线必须拒绝不完整的布局。
      const gpu::binding_layout entries[] = {
          {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::vertex, 64},
          {1, gpu::binding_kind::read_only_storage, gpu::shader_stage::vertex,
           short_layout ? 64u : 160u}};
      fields = device->request_bind_group_layout(std::span(entries).first(original ? 1 : 2));
      state = phase::mesh_schema;
      break;
    }
    case phase::mesh_schema: {
      if (!take(fields, schema))
        break;
      const gpu::binding inputs[] = {{0, camera.ref(), 0, 64}, {1, objects.ref(), 0, 160}};
      group = device->request_bind_group(schema.ref(), std::span(inputs).first(original ? 1 : 2));
      state = phase::mesh_group;
      break;
    }
    case phase::mesh_group: {
      if (!take(group, material))
        break;
      if (original) {
        fields = device->request_bind_group_layout({});
        state = phase::empty_schema;
        break;
      }
      auto ref = schema.ref();
      layout = device->request_pipeline_layout({&ref, 1});
      state = phase::mesh_layout;
      break;
    }
    case phase::empty_schema:
      if (!take(fields, empty_layout))
        break;
      group = device->request_bind_group(empty_layout.ref(), {});
      state = phase::empty_inputs;
      break;
    case phase::empty_inputs: {
      if (!take(group, empty_group))
        break;
      const gpu::binding_layout entry{0, gpu::binding_kind::read_only_storage,
                                      gpu::shader_stage::vertex, 160};
      fields = device->request_bind_group_layout({&entry, 1});
      state = phase::object_schema;
      break;
    }
    case phase::object_schema: {
      if (!take(fields, object_layout))
        break;
      const gpu::binding entry{0, objects.ref(), 0, 160};
      group = device->request_bind_group(object_layout.ref(), {&entry, 1});
      state = phase::object_inputs;
      break;
    }
    case phase::object_inputs: {
      if (!take(group, object_group))
        break;
      const gpu::bind_group_layout_ref layouts[] = {schema.ref(), empty_layout.ref(),
                                                    empty_layout.ref(), object_layout.ref()};
      layout = device->request_pipeline_layout(layouts);
      state = phase::mesh_layout;
      break;
    }
    case phase::mesh_layout:
      if (!take(layout, bindings))
        break;
      pending = device->request_shader_module(original ? meshVS : meshSingleVS);
      state = phase::mesh_vertex;
      break;
    case phase::mesh_vertex:
      if (!take(pending, vs))
        break;
      pending = device->request_shader_module(meshFS);
      state = phase::mesh_fragment;
      break;
    case phase::mesh_fragment: {
      if (!take(pending, fs))
        break;
      const gpu::vertex_stream_layout streams[] = {{20}};
      const gpu::vertex_attribute attributes[] = {{0, 0, 0, gpu::vertex_format::float3},
                                                  {1, 0, 12, gpu::vertex_format::float2}};
      gpu::graphics_pipeline_desc desc{
          bindings.ref(), {vs.ref(), original ? "meshVS" : "meshSingleVS"}, {fs.ref(), "meshFS"}};
      desc.vertices = {streams, attributes};
      pipeline = device->request_graphics_pipeline(desc);
      state = phase::mesh_pipeline;
      break;
    }
    case phase::mesh_pipeline: {
      if (short_layout) {
        auto rejected = pipeline.try_take();
        if (!rejected)
          break;
        CHECK_STEP(rejected->failed());
        std::puts("mesh-short-layout-rejected");
        short_layout = false;
        state = phase::mesh_fields;
        break;
      }
      if (instances == 1 && !take(pipeline, owner))
        break;
      auto encoder = device->create_command_encoder().value();
      if (instances == 1) {
        // 与独立浏览器样例相同，首条记录移出视野，第二条保持原位。
        constexpr float view_data[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        constexpr float object_data[] = {1, 0, 0, 8, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0,
                                         0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0,
                                         0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0};
        constexpr float vertex_data[] = {-1, -1, 0, 1, 0, 3, -1, 0, 1, 0, -1, 3, 0, 1, 0};
        CHECK_STEP(
            encoder.upload_buffer(camera.ref(), 0, std::as_bytes(std::span(view_data))).ok());
        CHECK_STEP(
            encoder.upload_buffer(objects.ref(), 0, std::as_bytes(std::span(object_data))).ok());
        CHECK_STEP(
            encoder.upload_buffer(vertices.ref(), 0, std::as_bytes(std::span(vertex_data))).ok());
      }
      const gpu::vertex_source sources[] = {{vertices.ref()}};
      const gpu::bind_group_ref groups[] = {material.ref(), empty_group.ref(), empty_group.ref(),
                                            object_group.ref()};
      if (original && instances == 1) {
        const gpu::bind_group_ref invalid[] = {material.ref(), {}};
        CHECK_STEP(
            encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, invalid).failed());
        const gpu::bind_group_ref reversed[] = {object_group.ref(), empty_group.ref(),
                                                empty_group.ref(), material.ref()};
        for (auto wrong : {std::span<const gpu::bind_group_ref>(groups, 3),
                           std::span<const gpu::bind_group_ref>(reversed)}) {
          CHECK_STEP(
              encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, wrong).ok());
          CHECK_STEP(
              encoder.draw_geometry(owner.ref(), {sources, {}, 3, 0, 3, instances}).failed());
          CHECK_STEP(encoder.end_pass().ok());
        }
      }
      // 先整体移出视野，再只把第二条对象记录移回。
      if (update) {
        const float shift[] = {update == 1 ? 8.f : -8.f};
        CHECK_STEP(encoder
                       .upload_buffer(update == 1 ? camera.ref() : objects.ref(),
                                      update == 1 ? 12 : 92, std::as_bytes(std::span(shift)))
                       .ok());
      }
      CHECK_STEP(encoder
                     .begin_render_pass(
                         target.ref(), gpu::attachment_load::clear,
                         std::span<const gpu::bind_group_ref>(groups).first(original ? 4 : 1))
                     .ok());
      if (update == 2) {
        material = {};
        empty_group = {};
        object_group = {};
        camera = {};
        objects = {};
      }
      CHECK_STEP(encoder.draw_geometry(owner.ref(), {sources, {}, 3, 0, 3, instances}).ok());
      CHECK_STEP(encoder.end_pass().ok());
      CHECK_STEP(encoder.read_texture(target.ref()).ok());
      auto cmd = std::move(encoder).finish().value();
      result = device->default_queue().submit(cmd).download;
      CHECK_STEP(result.has_value());
      state = phase::mesh_read;
      break;
    }
    case phase::mesh_read: {
      auto ready = result->status();
      if (!ready)
        break;
      CHECK_STEP(ready->ok());
      auto bytes = ready->value().bytes.view();
      CHECK_STEP(bytes.size() == 256);
      for (unsigned i = 0; i < bytes.size(); ++i) {
        unsigned expected = instances == 2 && update != 1 && (i % 4 == 0 || i % 4 == 3) ? 255 : 0;
        CHECK_STEP(std::to_integer<unsigned>(bytes[i]) == expected);
      }
      std::printf("mesh-ok instances=%u groups=%u update=%u\n", instances, original ? 4 : 1,
                  update);
      result.reset();
      if (instances == 1) {
        ++instances;
        state = phase::mesh_pipeline;
        break;
      }
      if (!original) {
        original = true;
        instances = 1;
        state = phase::mesh_fields;
        break;
      }
      if (update < 2) {
        ++update;
        state = phase::mesh_pipeline;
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
