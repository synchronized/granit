// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <granit/rendering/draw.h>
#include <optional>
#include <thread>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace {
namespace gpu = granit::gpu;
namespace rd = granit::rendering;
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

// 仅为固定探针声明目标接口，两个片元组有意共用绑定编号和字段名。
gpu::shader_library mesh_library() {
  constexpr auto vertex = gpu::shader_stage::vertex;
  constexpr auto fragment = gpu::shader_stage::fragment;
  using kind = gpu::binding_kind;
  gpu::shader_binding vs[] = {{0, 0, kind::uniform_buffer, vertex, 64},
                              {3, 0, kind::read_only_storage, vertex, 80}};
  gpu::shader_binding fs[] = {{1, 0, kind::uniform_buffer, fragment, 16},
                              {2, 0, kind::uniform_buffer, fragment, 16}};
  gpu::shader_member fields[] = {{"color", 1, 0, 0, 16, 16}, {"color", 2, 0, 0, 16, 16}};
  gpu::reflected_entry v[] = {{"meshVS", vertex, vs}};
  gpu::reflected_entry f[] = {{"shadeFS", fragment, fs, fields}};
  gpu::shader_artifact code[] = {{"mesh", meshVS, gpu::shader_reflection::create(v).value()},
                                 {"shade", shadeFS, gpu::shader_reflection::create(f).value()}};
  return gpu::shader_library::load(code).value();
}

std::array<rd::draw_list, 2> scene_packets(gpu::device& d, gpu::buffer&& vertices,
                                           const rd::material& active) {
  auto buffer = rd::geometry_buffer::adopt(d, std::move(vertices)).value();
  rd::vertex_stream streams[] = {{buffer, 0, 20}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                  {1, 0, 12, rd::vertex_format::float2}};
  auto geometry = rd::geometry::create(d, 3, streams, attrs).value();
  rd::primitive parts[] = {{geometry, 0, 3, 0}};
  auto model = rd::mesh::create(d, parts, 1).value();
  rd::object item;
  item.materials = {active};
  item.levels = {{0, model}};
  std::array items{item, item, item};
  items[0].world[3][0] = 8.f;
  items[1].world[3][0] = -8.f;
  for (auto& obj : items)
    obj.bounds = caors::math::sphere{{obj.world[3][0], 0, 0}, 4.f};
  rd::scene world(1);
  CHECK_STEP(world.replace({1, 0}, items).ok());
  auto snapshot = world.publish().value();
  // 首视图保守保留三条记录。第二视图只保留原来排在中间的对象。
  auto collect = [&](float x, float radius) {
    caors::math::frustum clip = {{{1, 0, 0}, radius - x}, {{-1, 0, 0}, radius + x},
                                 {{0, 1, 0}, 1},          {{0, -1, 0}, 1},
                                 {{0, 0, 1}, 1},          {{0, 0, -1}, 1}};
    rd::view view;
    CHECK_STEP(view.consume(snapshot, clip, {x, 0, 0}).ok());
    return rd::draw_list::collect(d, view).value();
  };
  return {collect(0, 16), collect(-8, 1)};
}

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
  std::optional<rd::material_instance> surface;
  std::optional<rd::prepared_material> preparing;
  std::optional<rd::draw_pipeline_request> resolving;
  gpu::bind_group_layout pass_layout;
  gpu::bind_group pass_group, tail_group;
  gpu::buffer light;
  std::array<rd::draw_list, 2> lists;
  unsigned camera_index{};
  static constexpr rd::instance_layout limit{80, 0, 160, rd::matrix_order::rows};
  std::vector<rd::draw_batch> batches;
  std::uint64_t tail_offset{};
  unsigned batch{};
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
    prepare_surface,
    pass_schema,
    batch_camera,
    batch_light,
    batch_objects,
    view_inputs,
    light_inputs,
    first_inputs,
    tail_inputs,
    batch_pipeline,
    batch_draw,
    batch_read,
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
                                      gpu::shader_stage::vertex, 80};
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
      const rd::parameter_desc values[] = {{1, "tint", "color", caors::vec4{1, 1, 0, 1}}};
      surface.emplace(rd::material_template::create("mesh", mesh_library(), "shade", "shadeFS", 0,
                                                    values, {}, {}, 2)
                          .value());
      preparing.emplace(surface->prepare(*device).value());
      state = phase::prepare_surface;
      break;
    }
    case phase::prepare_surface: {
      auto ready = preparing->poll(*device);
      CHECK_STEP(ready.ok());
      if (!ready.value())
        break;
      CHECK_STEP(surface->publish(*device, std::move(*preparing)).ok());
      auto active = surface->current(*device).value();
      lists = scene_packets(*device, std::move(vertices), active);
      batches = lists[0].batches(limit).value();
      CHECK_STEP(batches.size() == 2 && batches[0].count == 2 && batches[1].count == 1);
      const gpu::binding_layout field{0, gpu::binding_kind::uniform_buffer,
                                      gpu::shader_stage::fragment, 16};
      fields = device->request_bind_group_layout({&field, 1});
      state = phase::pass_schema;
      break;
    }
    case phase::pass_schema:
      if (!take(fields, pass_layout))
        break;
      buffer =
          device->request_buffer({64, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
      state = phase::batch_camera;
      break;
    case phase::batch_camera:
      if (!take(buffer, camera))
        break;
      buffer =
          device->request_buffer({16, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
      state = phase::batch_light;
      break;
    case phase::batch_light: {
      if (!take(buffer, light))
        break;
      const auto alignment = device->binding_limits().storage_offset_alignment;
      tail_offset = (limit.budget + alignment - 1) / alignment * alignment;
      buffer = device->request_buffer(
          {tail_offset + limit.stride, gpu::buffer_usage::storage | gpu::buffer_usage::copy_dst});
      state = phase::batch_objects;
      break;
    }
    case phase::batch_objects: {
      if (!take(buffer, objects))
        break;
      const gpu::binding input{0, camera.ref(), 0, 64};
      group = device->request_bind_group(schema.ref(), {&input, 1});
      state = phase::view_inputs;
      break;
    }
    case phase::view_inputs: {
      if (!take(group, material))
        break;
      const gpu::binding input{0, light.ref(), 0, 16};
      group = device->request_bind_group(pass_layout.ref(), {&input, 1});
      state = phase::light_inputs;
      break;
    }
    case phase::light_inputs: {
      if (!take(group, pass_group))
        break;
      const gpu::binding input{0, objects.ref(), 0, limit.budget};
      group = device->request_bind_group(object_layout.ref(), {&input, 1});
      state = phase::first_inputs;
      break;
    }
    case phase::first_inputs: {
      if (!take(group, object_group))
        break;
      const gpu::binding input{0, objects.ref(), tail_offset, limit.stride};
      group = device->request_bind_group(object_layout.ref(), {&input, 1});
      state = phase::tail_inputs;
      break;
    }
    case phase::tail_inputs: {
      if (!take(group, tail_group))
        break;
      auto active = surface->current(*device).value();
      const gpu::bind_group_layout_ref layouts[] = {schema.ref(), pass_layout.ref(),
                                                    active.layout(), object_layout.ref()};
      const gpu::vertex_stream_layout streams[] = {{20}};
      const gpu::vertex_attribute attrs[] = {{0, 0, 0, gpu::vertex_format::float3},
                                             {1, 0, 12, gpu::vertex_format::float2}};
      auto request = [&](std::span<const gpu::bind_group_layout_ref> groups) {
        return rd::draw_pipeline_request::begin(*device, active, mesh_library(), "mesh", "meshVS",
                                                gpu::texture_format::rgba8_unorm, {}, groups,
                                                {streams, attrs});
      };
      CHECK_STEP(request({}).failed());
      CHECK_STEP(request(std::span(layouts).first(2)).failed());
      resolving.emplace(request(layouts).value());
      state = phase::batch_pipeline;
      break;
    }
    case phase::batch_pipeline: {
      auto ready = resolving->try_take(*device);
      if (!ready)
        break;
      CHECK_STEP(ready->ok());
      owner = std::move(*ready).value();
      state = phase::batch_draw;
      break;
    }
    case phase::batch_draw: {
      auto encoder = device->create_command_encoder().value();
      if (!batch) {
        constexpr float identity[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        constexpr float factor[] = {0, 1, 1, 1};
        CHECK_STEP(encoder.upload_buffer(camera.ref(), 0, std::as_bytes(std::span(identity))).ok());
        CHECK_STEP(encoder.upload_buffer(light.ref(), 0, std::as_bytes(std::span(factor))).ok());
      }
      if (camera_index) {
        constexpr float shift[] = {8.f};
        CHECK_STEP(encoder.upload_buffer(camera.ref(), 12, std::as_bytes(std::span(shift))).ok());
      }
      auto& packets = lists[camera_index];
      auto part = batches[batch];
      bool single = part.count == 1;
      auto packed = packets.pack_instances(limit, part).value();
      CHECK_STEP(
          encoder.upload_buffer(objects.ref(), single ? tail_offset : 0, packed.view()).ok());
      const auto& packet = packets.packets()[part.first];
      const gpu::bind_group_ref groups[] = {material.ref(), pass_group.ref(),
                                            packet.binding.group(),
                                            single ? tail_group.ref() : object_group.ref()};
      const gpu::vertex_source sources[] = {{packet.part.source.streams()[0].buffer.ref()}};
      CHECK_STEP(encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, groups).ok());
      CHECK_STEP(encoder.draw_geometry(owner.ref(), {sources, {}, 3, 0, 3, part.count}).ok());
      CHECK_STEP(encoder.end_pass().ok());
      CHECK_STEP(encoder.read_texture(target.ref()).ok());
      auto cmd = std::move(encoder).finish().value();
      result = device->default_queue().submit(cmd).download;
      CHECK_STEP(result.has_value());
      state = phase::batch_read;
      break;
    }
    case phase::batch_read: {
      auto ready = result->status();
      if (!ready)
        break;
      CHECK_STEP(ready->ok());
      auto bytes = ready->value().bytes.view();
      CHECK_STEP(bytes.size() == 256);
      for (unsigned i = 0; i < bytes.size(); ++i) {
        unsigned expected = (batch || camera_index) && (i % 4 == 1 || i % 4 == 3) ? 255 : 0;
        CHECK_STEP(std::to_integer<unsigned>(bytes[i]) == expected);
      }
      std::printf("material-batch-ok view=%u first=%zu count=%u\n", camera_index,
                  batches[batch].first, batches[batch].count);
      result.reset();
      if (++batch < batches.size()) {
        state = phase::batch_draw;
        break;
      }
      if (!camera_index) {
        ++camera_index;
        batch = 0;
        batches = lists[1].batches(limit).value();
        CHECK_STEP(batches.size() == 1 && batches[0].first == 0 && batches[0].count == 1);
        CHECK_STEP(lists[1].packets()[0].id == lists[0].packets()[1].id);
        state = phase::batch_draw;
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
