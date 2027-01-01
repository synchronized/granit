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
  using pixel_format = gpu::texture_format;
  static constexpr pixel_format formats[]{
      pixel_format::rgba8_unorm,         pixel_format::r8_unorm,
      pixel_format::rg8_unorm,           pixel_format::rgba8_unorm_srgb,
      pixel_format::bc1_rgba_unorm,      pixel_format::bc3_rgba_unorm,
      pixel_format::bc5_rg_unorm,        pixel_format::bc7_rgba_unorm,
      pixel_format::bc7_rgba_unorm_srgb, pixel_format::astc_6x6_unorm,
      pixel_format::etc2_rgb8_unorm};
  unsigned index{};
  std::optional<gpu::readback> raw;
  // 单色块直接写固定端点，避免测试引入编码器。
  std::array<std::byte, 16> block(unsigned face) const {
    using enum gpu::texture_format;
    std::array<std::byte, 16> data{};
    bool white = face % 2 != 0;
    auto red = white ? std::byte{255} : std::byte{};
    switch (formats[index]) {
    case bc1_rgba_unorm:
    case bc3_rgba_unorm:
      data[formats[index] == bc1_rgba_unorm ? 1 : 9] = white ? std::byte{248} : std::byte{};
      break;
    case bc5_rg_unorm:
      data[0] = red;
      break;
    case bc7_rgba_unorm:
    case bc7_rgba_unorm_srgb:
      data.fill(red);
      data[0] = white ? std::byte{192} : std::byte{64}; // 模式 6，两个端点相同。
      break;
    case astc_6x6_unorm:
      data.fill(std::byte{255});
      data[0] = std::byte{252};
      data[1] = std::byte{253};
      data[8] = data[9] = red;
      break;
    case etc2_rgb8_unorm:
      data[0] = red;
      if (!white)
        data[4] = data[5] = std::byte{255};
      break;
    default:
      data[0] = static_cast<std::byte>(32 * (face + 1));
      data[3] = std::byte{255};
    }
    return data;
  }
  double expected(unsigned face) const {
    auto f = formats[index];
    if (gpu::describe_texture_format(f)->compressed)
      return face % 2 ? 255.0 : 0.0;
    double red = 32.0 * (face + 1);
    return f == pixel_format::rgba8_unorm_srgb ? 255 * std::pow((red / 255 + 0.055) / 1.055, 2.4)
                                               : red;
  }

  bool tick(gpu::device& d) {
    using usage = gpu::texture_usage;
    using dim = gpu::view_dimension;
    using format = gpu::texture_format;
    if (phase == 0) {
      while (index < std::size(formats) && !d.query_format(formats[index]).value().filterable) {
        CHECK_STEP(gpu::describe_texture_format(formats[index])->compressed);
        CHECK_STEP(d.check_texture({12, 12, 6, 2, formats[index], usage::sampled, true}).failed());
        std::printf("block-format-unavailable %u\n", static_cast<unsigned>(formats[index]));
        ++index;
      }
      if (index == std::size(formats)) {
        phase = 5;
        return true;
      }
      auto program = portable::program("sample_views");
#ifdef GRANIT_TEST_RELOAD_STAGES
      if (single) {
        auto format = gpu::target_shader_format();
        bool native = format == gpu::shader_format::spirv;
        auto bytes = native ? std::as_bytes(std::span(single_sampling::native)).subspan(0)
                            : std::as_bytes(std::span(single_sampling::web)).subspan(0);
        auto foreign = native ? std::as_bytes(std::span(single_sampling::web)).subspan(0)
                              : std::as_bytes(std::span(single_sampling::native)).subspan(0);
        CHECK_STEP(gpu::shader_library::load_archive(foreign).failed());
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
      auto info = gpu::describe_texture_format(formats[index]).value();
      auto side = formats[index] == format::bc7_rgba_unorm ? 12u
                  : info.compressed                        ? info.block_width
                                                           : 2u;
      gpu::texture_desc desc{
          side, side, 6, 2, formats[index], usage::sampled | usage::copy_dst | usage::copy_src,
          true};
      if (!index)
        desc.usage = desc.usage | usage::render_attachment;
      CHECK_STEP(d.check_texture(desc).ok());
      images[0] = d.request_texture(desc);
      if (info.compressed) {
        desc.usage = usage::render_attachment;
        CHECK_STEP(d.check_texture(desc).failed());
      }
      images[1] = d.request_texture(
          {3, 3, 1, 1, format::depth32_float, usage::render_attachment | usage::sampled});
      images[2] = d.request_texture(
          {6, 3, 1, 1, format::rgba8_unorm, usage::render_attachment | usage::copy_src});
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
          auto color = block(i);
          auto info = gpu::describe_texture_format(formats[index]).value();
          if (formats[index] == format::bc7_rgba_unorm) {
            // 12×12 的第二级为 6×6，源首偏移 8、行距 48，末行无尾部填充。
            std::array<std::byte, 88> source{};
            for (unsigned pos : {8u, 24u, 56u, 72u})
              std::copy(color.begin(), color.end(), source.begin() + pos);
            auto id = textures[0].ref();
            gpu::texture_region region{1, i, 0, 0, 6, 6};
            auto left = batch.remaining();
            CHECK_STEP(
                batch.upload_texture(id, region, {8, 48}, std::span(source).first(87)).failed());
            CHECK_STEP(batch.upload_texture(id, {1, i, 2, 0, 4, 4}, {}, color).failed());
            CHECK_STEP(batch.remaining().bytes == left.bytes &&
                       batch.remaining().operations == left.operations);
            CHECK_STEP(batch.upload_texture(id, region, {8, 48}, source).ok());
            CHECK_STEP(batch.remaining().bytes == left.bytes - 64);
            auto edge = block(i + 1);
            CHECK_STEP(batch.upload_texture(id, {1, i, 4, 4, 2, 2}, {}, edge).ok());
            CHECK_STEP(batch.upload_texture(id, {1, i, 4, 4, 2, 2}, {}, color).ok());
            continue;
          }
          auto side = info.compressed ? info.block_width / 2 : 1u;
          auto bytes = std::span(color).first(info.bytes_per_block);
          CHECK_STEP(
              batch.upload_texture(textures[0].ref(), {1, i, 0, 0, side, side}, {}, bytes).ok());
        }
        auto cmd = std::move(batch).finish().value();
        CHECK_STEP(q.submit(cmd).status == gpu::submit_status::accepted);
      };
      upload(0, 5);
      CHECK_STEP(q.submit(draw).issue == gpu::submit_issue::uninitialized_read);
      upload(5, 6);
      auto reader = d.create_command_encoder().value();
      CHECK_STEP(reader.read_texture(ready[4].ref()).ok());
      auto copy = std::move(reader).finish().value();
      raw = q.submit(copy).download;
      CHECK_STEP(raw);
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
      auto original = raw->status();
      if (!original)
        return false;
      CHECK_STEP(original->ok());
      auto payload = original->value().bytes.view();
      auto info = gpu::describe_texture_format(formats[index]).value();
      auto count = formats[index] == format::bc7_rgba_unorm ? 4u : 1u;
      CHECK_STEP(payload.size() == count * info.bytes_per_block);
      for (unsigned i = 0; i < count; ++i) {
        auto part = payload.subspan(i * info.bytes_per_block, info.bytes_per_block);
        CHECK_STEP(std::equal(part.begin(), part.end(), block(5).begin()));
      }
      auto result = pixels->status();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto bytes = result->value().bytes.view();
      CHECK_STEP(bytes.size() == 72);
      // 深度清为 0.5。依次检查遮挡、边缘、角点、相等、偏移临界值与偏移不足。
      constexpr int visible[] = {0, 3, 5, 9, 9, 0};
      for (unsigned i = 0; i < 6; ++i) {
        auto blue = std::to_integer<int>(bytes[48 + i * 4 + 2]);
        CHECK_STEP(std::abs(blue - visible[i] * 255.0 / 9) <= 1.0);
      }
      for (unsigned i = 0; i < 12; ++i) {
        CHECK_STEP(std::abs(std::to_integer<int>(bytes[i * 4]) - expected(5 - i % 6)) <=
                   (info.srgb ? 1 : 0));
        CHECK_STEP(std::abs(std::to_integer<int>(bytes[i * 4 + 1]) - expected(i % 6)) <=
                   (info.srgb ? 1 : 0));
        // 正入射、全金属、粗糙度 1 时镜面项为 base / (4π)，环境项为 base。
        const double x = (expected(i % 6) / 255.0) * (1 + 0.25 / 3.141592653589793);
        const double y = x * (x + 0.1) / (x * (x + 0.6) + 0.15);
        const double encoded =
            255 * (y < 0.0031308 ? 12.92 * y : 1.055 * std::pow(y, 1.0 / 2.4) - 0.055);
        CHECK_STEP(std::abs(std::to_integer<int>(bytes[i * 4 + 3]) - encoded) <= 1.0);
        CHECK_STEP(bytes[i * 4 + 2] == (i < 6 ? std::byte{255} : std::byte{}));
      }
#ifdef GRANIT_TEST_RELOAD_STAGES
      if (!single && !index) {
        *this = {};
        single = true;
        return false;
      }
      if (!index)
        std::puts("single-sampling-ok");
#endif
      if (!index)
        std::puts("array-cube-depth-ok");
      if (!index)
        std::puts("depth-comparison-pcf-ok");
      std::printf("format-sampling-ok %u\n", static_cast<unsigned>(formats[index]));
      auto next = index + 1;
      *this = {};
      index = next;
      return false;
    }
    return true;
  }
};
