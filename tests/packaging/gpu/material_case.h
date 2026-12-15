// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "portable.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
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
      if (!collect(images[0], source) || !collect(images[1], target) || !collect(filter, sampler))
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
        auto current = draw(d, active);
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
