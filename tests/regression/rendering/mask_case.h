// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../support/shaders/shaders.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <granit/rendering/material.h>

namespace mask_test {
namespace gpu = granit::gpu;
namespace rd = granit::rendering;

#define MASK_CHECK(expr)                                                                           \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "mask failed at %d: %s\n", __LINE__, #expr);                            \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

inline gpu::shader_library library() {
  gpu::shader_artifact artifacts[] = {
      portable::fullscreen_artifact(), portable::mask_color_artifact("color"),
      portable::mask_depth_artifact("depth"), portable::mask_shadow_artifact("shadow"),
      portable::mask_probe_artifact("probe")};
  return gpu::shader_library::load(artifacts).value();
}
inline rd::material_template definition(const gpu::shader_library& lib) {
  rd::parameter_desc fields[] = {{1, "opacity", "opacity", caors::vec4{1, 1, 1, 1}},
                                 {2, "cutoff", "cutoff", caors::vec4{0, 0, 0, 0.5f}}};
  rd::resource_parameter_desc image[] = {{3, "coverage", gpu::binding_kind::texture_2d, {1}}};
  auto make = [&](std::string_view name) {
    return rd::material_template::create({.family = "leaf",
                                          .library = lib,
                                          .shader = name,
                                          .entry = "main",
                                          .binding = 0,
                                          .parameters = fields,
                                          .resources = image,
                                          .alpha = rd::alpha_parameters{1, 2}})
        .value();
  };
  // 逻辑 ID 不变，故意更换字段名、默认值、物理偏移和资源槽。
  rd::parameter_desc depth_fields[] = {{2, "limit", "threshold", caors::vec4{0}},
                                       {1, "strength", "density", caors::vec4{0}}};
  rd::resource_parameter_desc depth_image[] = {{3, "mask", gpu::binding_kind::texture_2d, {3}}};
  auto depth = rd::material_template::create({.family = "leaf",
                                              .library = lib,
                                              .shader = "depth",
                                              .entry = "main",
                                              .binding = 2,
                                              .parameters = depth_fields,
                                              .resources = depth_image,
                                              .alpha = rd::alpha_parameters{1, 2}})
                   .value();
  auto probe = rd::material_template::create({.family = "leaf",
                                              .library = lib,
                                              .shader = "probe",
                                              .entry = "main",
                                              .binding = 0,
                                              .parameters = {fields, 1}})
                   .value();
  return make("color")
      .with_program("depth", depth)
      .value()
      .with_program("shadow", make("shadow"))
      .value()
      .with_program("probe", probe)
      .value();
}

class scenario {
  static constexpr std::array<unsigned, 4> alpha{0, 64, 128, 255};
  static constexpr std::array<float, 3> thresholds{0.5f, 1.f, 0.f};
  gpu::shader_library lib = library();
  rd::material_instance instance{definition(lib)};
  std::array<gpu::texture_request, 3> requests;
  std::array<std::optional<gpu::texture_view_request>, 3> views;
  std::array<gpu::texture_view, 3> images;
  std::optional<gpu::submission> upload;
  std::optional<rd::prepared_material> candidate;
  std::array<std::optional<rd::draw_pipeline_request>, 4> pending;
  std::array<gpu::graphics_pipeline, 4> pipelines;
  std::optional<gpu::readback> download;
  std::size_t round{}, pass{};
  bool started{};

  void draw(gpu::device& d) {
    auto color = instance.current(d).value();
    auto depth = color.program("depth").value();
    auto shadow = color.program("shadow").value();
    auto probe = color.program("probe").value();
    MASK_CHECK(color.revision() == instance.revision() && depth.revision() == color.revision() &&
               shadow.revision() == color.revision() && depth.alpha() == rd::alpha_mode::mask &&
               shadow.alpha() == rd::alpha_mode::mask && !color.discarded());
    auto e = d.create_command_encoder().value();
    auto target = images[1].ref();
    auto z = images[2].ref();
    if (pass == 1) {
      MASK_CHECK(e.begin_depth_pass({z}, depth.group()).ok());
      MASK_CHECK(e.draw(pipelines[1].ref(), 3).ok());
      MASK_CHECK(e.end_pass().ok());
      // 保留深度。无裁剪的全屏三角形仅在前一遍确实写入深度的像素通过。
      MASK_CHECK(e.begin_render_pass(target, gpu::attachment_load::clear, probe.group(),
                                     {z, gpu::attachment_load::load})
                     .ok());
    } else {
      MASK_CHECK(e.begin_render_pass(target, gpu::attachment_load::clear,
                                     pass == 0 ? color.group() : shadow.group(), {z})
                     .ok());
    }
    MASK_CHECK(e.draw(pipelines[pass == 1 ? 3 : pass].ref(), 3).ok());
    MASK_CHECK(e.end_pass().ok());
    MASK_CHECK(e.read_texture(target).ok());
    auto commands = std::move(e).finish().value();
    auto receipt = d.default_queue().submit(commands);
    MASK_CHECK(receipt.status == gpu::submit_status::accepted && receipt.download);
    download = receipt.download;
  }

public:
  bool advance(gpu::device& d) {
    using usage = gpu::texture_usage;
    using format = gpu::texture_format;
    if (!started) {
      requests[0] = d.request_texture({4, 4, 1, 1, {}, usage::copy_dst | usage::sampled});
      requests[1] = d.request_texture({4, 4, 1, 1, {}, usage::copy_src | usage::render_attachment});
      requests[2] =
          d.request_texture({4, 4, 1, 1, format::depth32_float, usage::render_attachment});
      started = true;
    }
    for (std::size_t i = 0; i < images.size(); ++i) {
      if (!images[i].empty())
        continue;
      if (!views[i]) {
        auto image = requests[i].try_take();
        if (!image)
          return false;
        MASK_CHECK(image->ok());
        views[i] = d.request_texture_view(image->value().ref());
        if (i == 0) {
          std::array<std::byte, 64> pixels{};
          for (std::size_t j = 0; j < 16; ++j)
            pixels[4 * j + 3] = static_cast<std::byte>(alpha[j % 4]);
          auto batch = d.create_upload_batch().value();
          MASK_CHECK(
              batch.upload_texture(image->value().ref(), {0, 0, 0, 0, 4, 4}, {}, pixels).ok());
          auto commands = std::move(batch).finish().value();
          upload = d.default_queue().submit(commands).observer;
          MASK_CHECK(upload);
        }
      }
      auto view = views[i]->try_take();
      if (!view)
        return false;
      MASK_CHECK(view->ok());
      images[i] = std::move(*view).value();
    }
    if (upload) {
      auto result = upload->status();
      if (!result)
        return false;
      MASK_CHECK(result->ok());
      upload.reset();
      rd::material_resources resources[] = {{3, images[0].ref()}};
      MASK_CHECK(instance.edit(d, resources).ok());
      MASK_CHECK(instance.set_alpha_mode(rd::alpha_mode::mask).ok());
      candidate = instance.prepare(d).value();
    }
    if (candidate) {
      auto ready = candidate->poll(d);
      MASK_CHECK(ready.ok());
      if (!ready.value())
        return false;
      MASK_CHECK(instance.publish(d, std::move(*candidate)).ok());
      candidate.reset();
      {
        auto color = instance.current(d).value();
        auto depth = color.program("depth").value();
        using request = rd::draw_pipeline_request;
        MASK_CHECK(request::begin(d, depth, lib, "fullscreen", "main", format::none).failed());
        auto begin = [&](rd::material m, format f, gpu::depth_state state) {
          return request::begin(d, m, lib, "fullscreen", "main", f, state).value();
        };
        gpu::depth_state write{gpu::compare_mode::less, true};
        pending[0] = begin(color, format::rgba8_unorm, write);
        pending[1] = begin(depth, format::none, write);
        pending[2] = begin(color.program("shadow").value(), format::rgba8_unorm, write);
        pending[3] = begin(color.program("probe").value(), format::rgba8_unorm,
                           {gpu::compare_mode::equal, false});
      }
    }
    for (std::size_t i = 0; i < pending.size(); ++i) {
      if (!pending[i])
        continue;
      auto result = pending[i]->try_take(d);
      if (!result)
        return false;
      MASK_CHECK(result->ok());
      // 重新解析期间保留上一轮所有者，避免将弱缓存自然淘汰误判为未命中。
      auto inspect = [&](const gpu::graphics_pipeline& pipeline) {
        gpu::resource_info root[1];
        MASK_CHECK(d.inspect(pipeline.ref(), root).value().written == 1);
        MASK_CHECK(root[0].kind == gpu::request_stage::graphics_pipeline);
        return root[0];
      };
      auto current = inspect(result->value());
      if (round) {
        MASK_CHECK(result->value().ref() != pipelines[i].ref());
        MASK_CHECK(current.id == inspect(pipelines[i]).id && current.public_ids >= 2);
      }
      for (std::size_t j = 0; j < i; ++j)
        MASK_CHECK(current.id != inspect(pipelines[j]).id);
      pipelines[i] = std::move(*result).value();
      pending[i].reset();
    }
    if (!download) {
      draw(d);
      return false;
    }
    auto result = download->status();
    if (!result)
      return false;
    MASK_CHECK(result->ok());
    auto bytes = result->value().bytes.view();
    MASK_CHECK(bytes.size() == 64);
    for (std::size_t i = 0; i < 16; ++i) {
      bool keep = static_cast<float>(alpha[i % 4]) / 255.f >= thresholds[round];
      // 全屏顶点深度为零，阴影编码为黑色且 alpha 为一，清除色为透明黑。
      for (std::size_t c = 0; c < 4; ++c) {
        auto expected = keep && (pass != 2 || c == 3) ? std::byte{255} : std::byte{};
        MASK_CHECK(bytes[i * 4 + c] == expected);
      }
    }
    download.reset();
    if (++pass == 3) {
      pass = 0;
      if (++round == thresholds.size()) {
        std::puts("material-pipeline-reuse-ok");
        std::puts("material-mask-ok");
        return true;
      }
      MASK_CHECK(instance.set(2, caors::vec4{0, 0, 0, thresholds[round]}).ok());
      candidate = instance.prepare(d).value();
    }
    return false;
  }
};
#undef MASK_CHECK
} // namespace mask_test
