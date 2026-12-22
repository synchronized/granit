// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct sample_views_case {
  gpu::texture_request images[3];
  gpu::texture textures[3];
  gpu::texture_view_request views[6];
  gpu::texture_view ready[6];
  gpu::sampler_request samplers[2];
  gpu::sampler filters[2];
  gpu::shader_module_request modules[2];
  gpu::shader_module shaders[2];
  gpu::bind_group_layout_request fields;
  gpu::bind_group_layout layout;
  gpu::pipeline_layout_request plan;
  gpu::pipeline_layout pipeline_layout;
  gpu::bind_group_request binding;
  gpu::bind_group group;
  gpu::graphics_pipeline_request building;
  gpu::graphics_pipeline pipeline;
  std::optional<gpu::readback> pixels;
  unsigned phase{};
  bool single{};

  bool tick(gpu::device& d) {
    using usage = gpu::texture_usage;
    using dim = gpu::view_dimension;
    using format = gpu::texture_format;
    if (phase == 0) {
      auto program = portable::program("sample_views");
#ifdef GRANIT_TEST_RELOAD_STAGES
      if (single) {
        auto format = gpu::target_shader_format();
        bool native = format == gpu::shader_format::spirv;
        auto bytes = native ? std::as_bytes(std::span(single_sampling::native)).subspan(0)
                            : std::as_bytes(std::span(single_sampling::web)).subspan(0);
        auto lib = gpu::shader_library::load_archive(bytes).value();
        auto other = native ? gpu::shader_format::wgsl : gpu::shader_format::spirv;
        CHECK_STEP(!lib.find_program({"test", "sample_views", other}));
        program = lib.find_program({"test", "sample_views", format});
        CHECK_STEP(program && program->vertex && program->fragment);
      }
#endif
      modules[0] = d.request_shader_module(program->vertex->code);
      modules[1] = d.request_shader_module(program->fragment->code);
      auto* entry = program->fragment->reflection.find("main", gpu::shader_stage::fragment);
      CHECK_STEP(entry && entry->bindings.size() == 5);
      gpu::binding_layout slots[5]{};
      for (auto& b : entry->bindings) {
        CHECK_STEP(b.binding < 5);
        slots[b.binding] = {b.binding, b.kind, b.visibility, 0, false, b.sampling};
      }
      CHECK_STEP(slots[0].sampling.dimension == dim::d2_array &&
                 slots[1].sampling.dimension == dim::cube &&
                 slots[2].sampling.sample_type == gpu::texture_sample_type::depth &&
                 slots[4].sampling.sampler == gpu::sampler_kind::comparison);
      fields = d.request_bind_group_layout(slots);
      images[0] =
          d.request_texture({2, 2, 6, 2, format::rgba8_unorm,
                             usage::sampled | usage::copy_dst | usage::render_attachment, true});
      images[1] = d.request_texture(
          {1, 1, 1, 1, format::depth32_float, usage::render_attachment | usage::sampled});
      images[2] = d.request_texture(
          {6, 2, 1, 1, format::rgba8_unorm, usage::render_attachment | usage::copy_src});
      samplers[0] = d.request_sampler();
      samplers[1] = d.request_sampler({.compare = gpu::compare_mode::less_equal});
      ++phase;
    }
    if (phase == 1) {
      for (unsigned i = 0; i < 3; ++i)
        if (!collect(images[i], textures[i]))
          return false;
      if (!collect(fields, layout))
        return false;
      auto id = textures[0].ref();
      views[0] = d.request_texture_view(id, {1, 1, 0, 0});
      views[1] = d.request_texture_view(id, {1, 1, 0, 6, dim::cube});
      views[2] = d.request_texture_view(textures[1].ref());
      views[3] = d.request_texture_view(textures[2].ref());
      views[4] = d.request_texture_view(id, {1, 1, 5, 1});
      views[5] = d.request_texture_view(id, {1, 1, 5, 1, dim::d2_array});
      gpu::bind_group_layout_ref groups[] = {layout.ref()};
      plan = d.request_pipeline_layout(groups);
      ++phase;
    }
    if (phase == 2) {
      for (unsigned i = 0; i < 6; ++i)
        if (!collect(views[i], ready[i]))
          return false;
      for (unsigned i = 0; i < 2; ++i)
        if (!collect(samplers[i], filters[i]) || !collect(modules[i], shaders[i]))
          return false;
      if (!collect(plan, pipeline_layout))
        return false;
      gpu::binding entries[] = {{0, ready[0].ref()},
                                {1, ready[1].ref()},
                                {2, ready[2].ref()},
                                {3, filters[0].ref()},
                                {4, filters[1].ref()}};
      binding = d.request_bind_group(layout.ref(), entries);
      entries[0] = {0, ready[4].ref()};
      auto wrong = d.request_bind_group(layout.ref(), entries).try_take();
      CHECK_STEP(wrong && wrong->failed());
      entries[0] = {0, ready[0].ref()};
      entries[4] = {4, filters[0].ref()};
      auto mismatch = d.request_bind_group(layout.ref(), entries).try_take();
      CHECK_STEP(mismatch && mismatch->failed());
      building = d.request_graphics_pipeline(
          {pipeline_layout.ref(), {shaders[0].ref(), "main"}, {shaders[1].ref(), "main"}});
      ++phase;
    }
    if (phase == 3) {
      if (!collect(binding, group) || !collect(building, pipeline))
        return false;
      auto q = d.default_queue();
      auto enc = d.create_command_encoder().value();
      CHECK_STEP(enc.begin_render_pass(ready[5].ref()).failed());
      CHECK_STEP(enc.begin_render_pass(ready[4].ref(), {}, group.ref()).failed());
      CHECK_STEP(enc.begin_depth_pass({ready[2].ref()}, group.ref()).failed());
      CHECK_STEP(enc.begin_depth_pass({ready[2].ref(), {}, 0.5f}).ok());
      CHECK_STEP(enc.end_pass().ok());
      CHECK_STEP(enc.begin_render_pass(ready[3].ref(), {}, group.ref()).ok());
      CHECK_STEP(enc.draw(pipeline.ref(), 3).ok());
      CHECK_STEP(enc.end_pass().ok());
      CHECK_STEP(enc.read_texture(ready[3].ref()).ok());
      auto draw = std::move(enc).finish().value();
      auto upload = [&](unsigned first, unsigned end) {
        auto batch = d.create_upload_batch().value();
        for (unsigned i = first; i < end; ++i) {
          std::array<std::byte, 4> color{
              static_cast<std::byte>(32 * (i + 1)), {}, {}, std::byte{255}};
          CHECK_STEP(batch.upload_texture(textures[0].ref(), {1, i, 0, 0, 1, 1}, {}, color).ok());
        }
        auto cmd = std::move(batch).finish().value();
        CHECK_STEP(q.submit(cmd).status == gpu::submit_status::accepted);
      };
      upload(0, 5);
      CHECK_STEP(q.submit(draw).issue == gpu::submit_issue::uninitialized_read);
      upload(5, 6);
      for (auto& view : ready)
        view.reset();
      for (auto& image : textures)
        image.reset();
      group.reset();
      pipeline.reset();
      pixels = q.submit(draw).download;
      CHECK_STEP(pixels);
      ++phase;
    }
    if (phase == 4) {
      auto result = pixels->status();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto bytes = result->value().bytes.view();
      CHECK_STEP(bytes.size() == 48);
      for (unsigned i = 0; i < 12; ++i) {
        CHECK_STEP(bytes[i * 4] == static_cast<std::byte>(32 * (6 - i % 6)));
        CHECK_STEP(bytes[i * 4 + 1] == static_cast<std::byte>(32 * (1 + i % 6)));
        // 正入射、全金属、粗糙度 1 时镜面项为 base / (4π)，环境项为 base。
        const double x = (32.0 * (1 + i % 6) / 255.0) * (1 + 0.25 / 3.141592653589793);
        const double y = x * (x + 0.1) / (x * (x + 0.6) + 0.15);
        const double encoded = 255 * (1.055 * std::pow(y, 1.0 / 2.4) - 0.055);
        CHECK_STEP(std::abs(std::to_integer<int>(bytes[i * 4 + 3]) - encoded) <= 1.0);
        CHECK_STEP(bytes[i * 4 + 2] == (i < 6 ? std::byte{255} : std::byte{}));
      }
#ifdef GRANIT_TEST_RELOAD_STAGES
      if (!single) {
        *this = {};
        single = true;
        return false;
      }
      std::puts("single-sampling-ok");
#endif
      std::puts("array-cube-depth-ok");
      *this = {};
      phase = 5;
    }
    return true;
  }
};
