// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifdef GRANIT_TEST_RELOAD_STAGES
// 只有 CPU 制品和实例跨设备。每次重建重新准备并发布，旧快照保留到新候选就绪。
struct reload_case {
  static gpu::shader_program select(bool update) {
    auto bytes = update ? std::as_bytes(std::span(reload_stages::updated)).subspan(0)
                        : std::as_bytes(std::span(reload_stages::original)).subspan(0);
    auto key = update ? std::as_bytes(std::span(reload_stages::updated_key)).subspan(0)
                      : std::as_bytes(std::span(reload_stages::original_key)).subspan(0);
    auto lib = gpu::shader_library::load_archive(bytes).value();
    auto format = gpu::target_shader_format();
    CHECK_STEP(!lib.find("fs") && !lib.find_program({"reload", "default", format}));
    auto program = lib.find_program({"reload", "default", format, key});
    CHECK_STEP(program && program->vertex && program->fragment);
    auto other =
        format == gpu::shader_format::spirv ? gpu::shader_format::wgsl : gpu::shader_format::spirv;
    auto foreign = lib.find_program({"reload", "default", other, key});
    CHECK_STEP(foreign);
    rd::parameter_desc fields[] = {
        {caors::guid::from_bytes({7}), "color", "tint", caors::vec4{0, 1, 0, 1}}};
    rd::material_template_desc desc{.family = "base", .parameters = fields};
    CHECK_STEP(rd::material_template::create(foreign, desc).failed());
    CHECK_STEP(rd::material_template::create({}, desc).failed());
    desc.library = lib;
    CHECK_STEP(rd::material_template::create(program, desc).failed());
    return program;
  }

  static rd::material_template definition(bool update, unsigned slot) {
    caors::mat3 basis{0.f}, bone{0.f};
    caors::mat4 transform{0.f}, frame{0.f};
    basis[2][1] = 2;
    transform[1][2] = 3;
    bone[2][0] = 4;
    frame[3][1] = 5;
    rd::parameter_desc fields[] = {
        {caors::guid::from_bytes({7}), update ? "renamed" : "color", "tint",
         caors::vec4{0, 1, 0, 1}},
        {caors::guid::from_bytes({8}), "basis", "basis", basis},
        {caors::guid::from_bytes({9}), "transform", "transform", transform},
        {caors::guid::from_bytes({10}), "bones", "bones", caors::vector<caors::mat3>{basis, bone}},
        {caors::guid::from_bytes({11}), "frames", "frames",
         caors::vector<caors::mat4>{transform, frame}}};
    return rd::material_template::create(select(update),
                                         {.family = slot ? "accent" : "base", .parameters = fields})
        .value();
  }
  rd::material_instance instances[2]{rd::material_instance{definition(false, 0)},
                                     rd::material_instance{definition(false, 1)}};
  std::optional<rd::prepared_material> pending[2];
  std::optional<rd::draw_pipeline_request> resolving;
  gpu::graphics_pipeline pipeline, previous;
  std::array<std::optional<rd::draw_pipeline_request>, 3> overrides;
  std::array<gpu::graphics_pipeline, 2> specialized;
  gpu::texture_request allocating;
  std::optional<gpu::texture_view_request> viewing;
  gpu::texture_view target;
  gpu::buffer_request vertices;
  rd::mesh model;
  rd::scene world{2};
  rd::object_id ids[2];
  std::array<rd::visibility, 2> retained;
  struct sample {
    gpu::readback pixels;
    unsigned mask;
  };
  std::vector<sample> samples;
  unsigned round{};

  void start(gpu::device& d) {
    if (!round) {
      CHECK_STEP(instances[0].set(caors::guid::from_bytes({7}), caors::vec4{1, 0, 0, 1}).ok());
      CHECK_STEP(instances[1].set(caors::guid::from_bytes({7}), caors::vec4{1, 1, 0, 1}).ok());
    }
    for (unsigned i = 0; i < 2; ++i) {
      if (round)
        CHECK_STEP(instances[i].current(d).failed());
      pending[i] = instances[i].prepare(d).value();
    }
    vertices = d.request_buffer({36, gpu::buffer_usage::vertex});
    allocating = d.request_texture(
        {4, 4, 1, 1, {}, gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src});
  }

  std::array<rd::visibility, 2> publish(gpu::device& d) {
    std::array<rd::object, 2> objects;
    for (unsigned i = 0; i < 2; ++i) {
      auto& item = objects[i];
      float x = i ? 2.0f : -2.0f;
      item.world[3][0] = x;
      item.bounds = caors::math::sphere{{x, 0, 0}, 0.25f};
      item.levels = {{0, model}};
      item.materials = {instances[i].current(d).value()};
    }
    if (round == 1) {
      rd::change changes[] = {{rd::operation::update, ids[0], objects[0]},
                              {rd::operation::update, ids[1], objects[1]}};
      CHECK_STEP(world.apply({1, 1}, changes).ok());
    } else {
      auto created = world.replace({1, 0}, objects).value();
      CHECK_STEP(created.size() == 2);
      std::copy(created.begin(), created.end(), ids);
    }
    auto snapshot = world.publish().value();
    std::array<rd::visibility, 2> views;
    for (unsigned i = 0; i < 2; ++i) {
      float x = objects[i].world[3][0];
      caors::math::frustum clip = {{{1, 0, 0}, 1 - x}, {{-1, 0, 0}, 1 + x}, {{0, 1, 0}, 1},
                                   {{0, -1, 0}, 1},    {{0, 0, 1}, 1},      {{0, 0, -1}, 1}};
      CHECK_STEP(views[i].consume(snapshot, clip, {x, 0, 0}).ok());
    }
    return views;
  }

  void draw(gpu::device& d, const std::array<rd::visibility, 2>& views,
            const gpu::graphics_pipeline& selected, bool updated_color, bool eight = false) {
    for (unsigned i = 0; i < 2; ++i) {
      auto list = rd::draw_list::collect(d, views[i]).value();
      CHECK_STEP(list.packets().size() == 1);
      auto& packet = list.packets().front();
      CHECK_STEP(packet.id == ids[i]);
      auto current = instances[i].current(d).value();
      CHECK_STEP((packet.binding.group() == current.group()) == (round == 0 || updated_color));
      // 顶点由 VertexID 生成，视图决定对象，绘制范围和绑定取自同一个快照。
      auto encoder = d.create_command_encoder().value();
      CHECK_STEP(
          encoder
              .begin_render_pass(target.ref(), gpu::attachment_load::clear, packet.binding.group())
              .ok());
      CHECK_STEP(encoder.draw(selected.ref(), packet.part.count).ok());
      CHECK_STEP(encoder.end_pass().ok());
      CHECK_STEP(encoder.read_texture(target.ref()).ok());
      auto commands = std::move(encoder).finish().value();
      auto sent = d.default_queue().submit(commands);
      CHECK_STEP(sent.status == gpu::submit_status::accepted && sent.download);
      // 从低位到高位为 RGBA。原版红、黄，更新后蓝、品红。
      auto mask = updated_color ? (i ? 13u : 12u) : (i ? 11u : 9u);
      samples.push_back({*sent.download, eight ? 14u : mask});
    }
  }

  bool advance(gpu::device& d) {
    if (model.primitives().empty()) {
      auto result = vertices.try_take();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto buffer = rd::geometry_buffer::adopt(d, std::move(*result).value()).value();
      rd::vertex_stream streams[] = {{buffer, 0, 12}};
      rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
      auto geometry = rd::geometry::create(d, 3, streams, attrs).value();
      rd::primitive parts[] = {{geometry, 0, 3, 0}};
      model = rd::mesh::create(d, parts, 1).value();
    }
    if (target.empty()) {
      if (!viewing) {
        auto image = allocating.try_take();
        if (!image)
          return false;
        CHECK_STEP(image->ok());
        viewing = d.request_texture_view(image->value().ref());
      }
      if (!collect(*viewing, target))
        return false;
      viewing.reset();
    }
    if (pending[0]) {
      bool complete = true;
      for (auto& candidate : pending) {
        auto ready = candidate->poll(d);
        CHECK_STEP(ready.ok());
        complete &= ready.value();
      }
      if (!complete)
        return false;
      for (unsigned i = 0; i < 2; ++i) {
        CHECK_STEP(instances[i].publish(d, std::move(*pending[i])).ok());
        pending[i].reset();
      }
      if (!round) {
        auto program = select(false);
        auto* shader = program->fragment;
        CHECK_STEP(shader);
        auto* entry = shader->reflection.find("fs", gpu::shader_stage::fragment);
        CHECK_STEP(entry && entry->constants.size() == 1);
        CHECK_STEP(entry->constants.front().default_value == 4);
        CHECK_STEP(!entry->specialize("vertex_shift", 8));
        // 请求返回后复用同一块栈内存。编号从当前目标制品反射取得。
        gpu::pipeline_constant value{};
        for (unsigned i = 0; i < overrides.size(); ++i) {
          // 第三个请求使用合法范围内、模块未声明的编号。
          auto resolved = entry->specialize("sample_count", i == 0 ? 4 : 8);
          CHECK_STEP(resolved);
          value = *resolved;
          if (i == 2)
            value.id ^= 1u;
          overrides[i] = rd::draw_pipeline_request::begin(d, instances[0].current(d).value(),
                                                          gpu::texture_format::rgba8_unorm, {}, {},
                                                          {}, {{}, std::span(&value, 1)})
                             .value();
        }
      }
      resolving = rd::draw_pipeline_request::begin(d, instances[0].current(d).value(),
                                                   gpu::texture_format::rgba8_unorm)
                      .value();
    }
    bool waiting = false;
    for (unsigned i = 0; i < overrides.size(); ++i) {
      if (!overrides[i])
        continue;
      auto result = overrides[i]->try_take(d);
      if (!result) {
        waiting = true;
        continue;
      }
      if (i == 2) {
        CHECK_STEP(result->failed());
      } else {
        CHECK_STEP(result->ok());
        specialized[i] = std::move(*result).value();
      }
      overrides[i].reset();
    }
    if (waiting)
      return false;
    if (resolving) {
      auto result = resolving->try_take(d);
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      pipeline = std::move(*result).value();
      resolving.reset();
      if (!round) {
        auto invalid = rd::draw_pipeline_request::begin(d, instances[0].current(d).value(),
                                                        granit_tests::library(), "mesh", "main",
                                                        gpu::texture_format::rgba8_unorm);
        CHECK_STEP(invalid.failed());
      }
      auto views = publish(d);
      draw(d, views, pipeline, round != 0);
      if (!round) {
        draw(d, views, specialized[0], false);
        draw(d, views, specialized[1], false, true);
        specialized = {};
        retained = std::move(views);
      }
      if (round == 1) {
        CHECK_STEP(retained[0].source()->revision() < views[0].source()->revision());
        CHECK_STEP(world.stats().live == 2);
        // 新版已经提交，再从旧视图收集，防止原地覆盖参数或读到最新绑定。
        draw(d, retained, previous, false);
        retained = {};
        previous.reset();
        CHECK_STEP(world.stats().live == 1);
      }
    }
    for (auto& sample : samples) {
      auto result = sample.pixels.status();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto bytes = result->value().bytes.view();
      CHECK_STEP(bytes.size() == 64);
      for (std::size_t i = 0; i < bytes.size(); ++i)
        CHECK_STEP(bytes[i] == ((sample.mask & (1u << (i % 4))) ? std::byte{255} : std::byte{}));
    }
    samples.clear();
    if (++round == 1) {
      std::puts("pipeline-specialization-ok");
      previous = std::move(pipeline);
      for (unsigned i = 0; i < 2; ++i) {
        auto active = instances[i].current(d).value();
        auto migration = instances[i].migrate(definition(true, i)).value();
        CHECK_STEP(migration.applied && migration.retained.size() == 1);
        if (i)
          CHECK_STEP(instances[i].set(caors::guid::from_bytes({7}), caors::vec4{1, 0, 1, 1}).ok());
        pending[i] = instances[i].prepare(d).value();
        CHECK_STEP(instances[i].current(d).value().group() == active.group());
      }
      return false;
    }
    world = rd::scene{2};
    model = {};
    pipeline.reset();
    target.reset();
    if (round == 2)
      std::puts("scene-reload-ok");
    std::puts(round == 2 ? "shader-update-ok" : "device-rebuild-ok");
    return true;
  }
};
#endif
