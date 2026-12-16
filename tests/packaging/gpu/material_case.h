// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../../examples/common/portable.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/rendering/draw.h>
#include <granit/rendering/material.h>

namespace material_test {
namespace rd = granit::rendering;
namespace gpu = granit::gpu;
#define MATERIAL_CHECK(expr)                                                                       \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "material failed at %d: %s\n", __LINE__, #expr);                        \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

inline gpu::shader_library library() {
  constexpr auto stage = gpu::shader_stage::fragment;
  gpu::shader_binding bindings[] = {{0, 0, gpu::binding_kind::uniform_buffer, stage, 16},
                                    {0, 1, gpu::binding_kind::texture_2d, stage},
                                    {0, 2, gpu::binding_kind::sampler, stage}};
  gpu::shader_member members[] = {{"tint", 0, 0, 0, 16, 16, 16, 1}};
  gpu::reflected_entry entries[] = {{"main", stage, bindings, members}};
  gpu::reflected_entry vertex[] = {{"main", gpu::shader_stage::vertex}};
#ifdef __EMSCRIPTEN__
  auto vs = gpu::shader_code::wgsl(portable::triangle_text);
  auto fs = gpu::shader_code::wgsl(portable::sample_text);
#else
  auto vs = gpu::shader_code::validated_spirv(portable::triangle_words);
  auto fs = gpu::shader_code::validated_spirv(portable::sample_words);
#endif
  gpu::shader_artifact artifacts[] = {
      {"triangle", vs, gpu::shader_reflection::create(vertex).value()},
      {"sample", fs, gpu::shader_reflection::create(entries).value()}};
  return gpu::shader_library::load(artifacts).value();
}
inline rd::material_template surface() {
  rd::parameter_desc fields[] = {{7, "颜色", "tint", rd::float4{1, 0, 0, 1}}};
  return rd::material_template::create("surface", library(), "sample", "main", 0, fields).value();
}
class scenario {
  enum class phase { image, views, first, pipeline, second, results, complete };
  phase step = phase::image;
  gpu::buffer_request vertices;
  gpu::buffer allocation;
  gpu::texture_request image;
  gpu::texture_view_request images[2];
  gpu::texture_view source, target;
  gpu::sampler_request filter;
  gpu::sampler sampler;
  std::optional<rd::material_instance> instance;
  std::optional<rd::prepared_material> candidate, late;
  std::optional<rd::draw_pipeline_request> resolving;
  gpu::graphics_pipeline pipeline;
  gpu::command_buffer old;
  std::optional<gpu::readback> red, blue;
  template <class T> static bool collect(gpu::request<T>& request, T& owner) {
    if (!owner.empty())
      return true;
    auto ready = request.try_take();
    if (!ready)
      return false;
    MATERIAL_CHECK(ready->ok());
    owner = std::move(*ready).value();
    return true;
  }
  gpu::command_buffer draw(gpu::device& d, rd::material snapshot) {
    auto encoder = d.create_command_encoder().value();
    MATERIAL_CHECK(
        encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, snapshot.group())
            .ok());
    MATERIAL_CHECK(encoder.draw(pipeline.ref(), 3).ok());
    MATERIAL_CHECK(encoder.end_pass().ok());
    MATERIAL_CHECK(encoder.read_texture(target.ref()).ok());
    return std::move(encoder).finish().value();
  }

public:
  void start(gpu::device& d) {
    auto usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
                 gpu::texture_usage::sampled;
    vertices = d.request_buffer({36, gpu::buffer_usage::vertex});
    image = d.request_texture({32, 16, 2, 1, {}, usage});
    filter = d.request_sampler();
    instance.emplace(surface());
  }
  bool advance(gpu::device& d, gpu::device& peer) {
    auto q = d.default_queue();
    rd::material_resources resources[] = {{1, source.ref()}, {2, sampler.ref()}};
    switch (step) {
    case phase::image: {
      auto ready = image.try_take();
      if (!ready)
        return false;
      MATERIAL_CHECK(ready->ok());
      for (unsigned i = 0; i < 2; ++i)
        images[i] = d.request_texture_view(ready->value().ref(), {0, 1, i, 1});
      step = phase::views;
      break;
    }
    case phase::views: {
      if (!collect(images[0], source) || !collect(images[1], target) || !collect(filter, sampler) ||
          !collect(vertices, allocation))
        return false;
      auto encoder = d.create_command_encoder().value();
      MATERIAL_CHECK(encoder.begin_render_pass(source.ref()).ok());
      MATERIAL_CHECK(encoder.end_pass().ok());
      auto clear = std::move(encoder).finish().value();
      MATERIAL_CHECK(q.submit(clear).status == gpu::submit_status::accepted);
      resources[0] = {1, source.ref()};
      resources[1] = {2, sampler.ref()};
      MATERIAL_CHECK(instance->prepare(peer, resources).failed());
      MATERIAL_CHECK(instance->prepare(d).failed());
      auto abandoned = instance->prepare(d, resources);
      MATERIAL_CHECK(abandoned.ok());
      candidate = instance->prepare(d, resources).value();
      MATERIAL_CHECK(abandoned.value().poll(d).error() == rd::material_issue::stale);
      MATERIAL_CHECK(instance->publish(d, std::move(*candidate)).error() ==
                     rd::material_issue::not_ready);
      step = phase::first;
      break;
    }
    case phase::first:
    case phase::second: {
      auto ready = candidate->poll(d);
      MATERIAL_CHECK(ready.ok());
      if (!ready.value())
        return false;
      MATERIAL_CHECK(instance->publish(d, std::move(*candidate)).ok());
      auto active = instance->current(d).value();
      MATERIAL_CHECK(instance->current(peer).failed());
      if (step == phase::first) {
        auto request = [&] {
          return rd::draw_pipeline_request::begin(d, active, library(), "triangle", "main",
                                                  gpu::texture_format::rgba8_unorm)
              .value();
        };
        auto cancelled = request();
        resolving = request();
        step = phase::pipeline;
      } else {
        MATERIAL_CHECK(instance->publish(d, std::move(*late)).error() == rd::material_issue::stale);
        MATERIAL_CHECK(instance->current(d).value().revision() == active.revision());
        auto scene_snapshot = [&]() {
          auto buffer = rd::geometry_buffer::adopt(d, std::move(allocation)).value();
          rd::vertex_stream streams[] = {{buffer, 0, 12}};
          rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
          auto geometry = rd::geometry::create(d, 3, streams, attrs).value();
          rd::primitive parts[] = {{geometry, 0, 3, 0}};
          auto model = rd::mesh::create(d, parts, 1).value();
          rd::object item;
          item.materials = {active};
          item.levels = {{0, {}}, {10, model}};
          rd::scene world(1);
          std::array items{item, item, item, item, item};
          for (unsigned i = 0; i < items.size(); ++i) {
            items[i].world[3][0] = float(i);
            items[i].bounds = caors::math::sphere{{float(i), 0, 0}, 0.25f};
          }
          auto id = world.replace({1, 0}, items).value().front();
          auto snapshot = world.publish().value();
          rd::change changes[] = {{rd::operation::remove, id}};
          MATERIAL_CHECK(world.apply({1, 1}, changes).ok());
          MATERIAL_CHECK(world.publish().error() == rd::scene_issue::capacity);
          MATERIAL_CHECK(!world.contains(id));
          return snapshot;
        }();
        rd::view camera;
        caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                     {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
        {
          // 相机只看到前两个物体，光源视图还必须收集画面外的投影物。
          rd::view receiver, light;
          MATERIAL_CHECK(receiver.consume(scene_snapshot, clip, {0, 0, 0}).ok());
          clip.right.distance = 4;
          MATERIAL_CHECK(light.consume(scene_snapshot, clip, {0, 0, 0}).ok());
          auto visible = rd::draw_list::collect(d, receiver).value();
          auto casters = rd::draw_list::collect(d, light).value();
          MATERIAL_CHECK(visible.packets().size() == 2 && casters.packets().size() == 5);
          MATERIAL_CHECK(casters.packets().back().id == scene_snapshot.objects()[4].id);
          MATERIAL_CHECK(receiver.demands().size() == 2 && light.demands().size() == 5);
        }
        MATERIAL_CHECK(camera.consume(scene_snapshot, clip, {0, 0, 0}).ok());
        MATERIAL_CHECK(camera.visible().size() == 5 && camera.visible()[0].resident == 1);
        MATERIAL_CHECK(camera.demands().size() == 5 && camera.demands()[0].desired == 0);
        rd::view distant;
        MATERIAL_CHECK(distant.consume(scene_snapshot, clip, {20, 0, 0}).ok());
        MATERIAL_CHECK(distant.demands().empty());
        rd::demand_source near_source, far_source;
        auto near_batch = near_source.full(camera).value();
        auto far_batch = far_source.full(distant).value();
        MATERIAL_CHECK(near_batch.entries().size() == 5 && far_batch.entries().size() == 5);
        MATERIAL_CHECK(near_batch.entries()[0].id == far_batch.entries()[0].id);
        MATERIAL_CHECK(near_batch.entries()[0].desired == 0 && far_batch.entries()[0].desired == 1);
        auto distant_list = rd::draw_list::collect(d, distant).value();
        MATERIAL_CHECK(distant_list.packets().size() == 5);
        MATERIAL_CHECK(distant_list.packets()[0].binding.revision() == active.revision());
        MATERIAL_CHECK(far_source.close().ok());
        distant = {};
        MATERIAL_CHECK(scene_snapshot.holders() == 2);
        auto& object = scene_snapshot.objects()[0].value;
        MATERIAL_CHECK(object.levels[1].resident->primitives()[0].source.valid_for(d));
        MATERIAL_CHECK(rd::draw_list::collect(peer, camera).failed());
        auto list = rd::draw_list::collect(d, camera).value();
        camera = {};
        std::optional<std::uint64_t> keys[] = {2, 1, {}, 0, 0};
        MATERIAL_CHECK(list.sort({}).failed());
        MATERIAL_CHECK(list.sort(keys).ok());
        MATERIAL_CHECK(list.packets()[0].world[3][0] == 1 && list.packets()[1].world[3][0] == 0);
        MATERIAL_CHECK(list.packets()[2].world[3][0] == 2 && list.packets()[3].world[3][0] == 3);
        MATERIAL_CHECK(list.batches(0).failed());
        auto groups = list.batches(2).value();
        MATERIAL_CHECK(groups.size() == 3 && groups[0].count == 2 && groups[2].first == 4 &&
                       groups[2].count == 1);
        MATERIAL_CHECK(list.pack_instances({64, 0, 319}).failed());
        MATERIAL_CHECK(list.pack_instances({64, 16, 400}).failed());
        auto packed = list.pack_instances({80, 16, 400}).value();
        MATERIAL_CHECK(packed.view().size() == 400);
        float x{};
        std::memcpy(&x, packed.view().data() + 64, 4);
        MATERIAL_CHECK(x == 1 && packed.view()[0] == std::byte{});
        auto current = draw(d, list.packets()[0].binding);
        sampler.reset();
        source.reset();
        instance.reset();
        candidate.reset();
        late.reset();
        target.reset();
        pipeline.reset();
        auto a = q.submit(old), b = q.submit(current);
        MATERIAL_CHECK(a.download && b.download);
        red = a.download;
        blue = b.download;
        step = phase::results;
      }
      break;
    }
    case phase::pipeline: {
      if (pipeline.empty()) {
        auto result = resolving->try_take(d);
        if (!result)
          return false;
        MATERIAL_CHECK(result->ok());
        pipeline = std::move(*result).value();
        MATERIAL_CHECK(resolving->try_take(d)->failed());
        auto first = instance->current(d).value();
        old = draw(d, first);
        MATERIAL_CHECK(instance->prepare(d).failed());
        MATERIAL_CHECK(instance->current(d).value().group() == first.group());
        late = instance->prepare(d, resources).value();
      }
      auto ready = late->poll(d);
      MATERIAL_CHECK(ready.ok());
      if (!ready.value())
        return false;
      MATERIAL_CHECK(instance->set(7, rd::float4{0, 0, 1, 1}).ok());
      candidate = instance->prepare(d, resources).value();
      step = phase::second;
      break;
    }
    case phase::results: {
      auto a = red->status(), b = blue->status();
      if (!a || !b)
        return false;
      MATERIAL_CHECK(a->ok() && b->ok());
      auto pixel = [](auto& result) {
        auto bytes = result.value().bytes.view();
        MATERIAL_CHECK(bytes.size() == 32 * 16 * 4);
        return bytes.subspan(4 * (32 * 12 + 8), 4);
      };
      std::array<std::byte, 4> rgba{std::byte{255}, {}, {}, std::byte{255}};
      MATERIAL_CHECK(std::ranges::equal(pixel(*a), rgba));
      std::swap(rgba[0], rgba[2]);
      MATERIAL_CHECK(std::ranges::equal(pixel(*b), rgba));
      red.reset();
      blue.reset();
      step = phase::complete;
      std::puts("material-publication-ok");
      return true;
    }
    case phase::complete:
      return true;
    }
    return false;
  }
};
#undef MATERIAL_CHECK
} // namespace material_test
