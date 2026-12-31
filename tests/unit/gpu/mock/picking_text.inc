// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

TEST_CASE("Canvas 交替图集复用绑定，区分采样器并保留裁剪批次", "[standard_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto d = open_ready(root, 4096);
    auto take = [&](auto request) {
      root.poll();
      auto ready = request.try_take();
      REQUIRE(ready);
      REQUIRE(ready->ok());
      return std::move(*ready).value();
    };
    auto texture =
        take(d.request_texture({4, 4, 1, 1, texture_format::rgba8_unorm, texture_usage::sampled}));
    auto a = take(d.request_texture_view(texture.ref()));
    auto b = take(d.request_texture_view(texture.ref()));
    auto first = take(d.request_sampler());
    auto second = take(d.request_sampler({filter_mode::linear, filter_mode::linear}));
    rd::canvas_list list;
    auto append = [&](auto& view, auto& sampler, std::optional<rd::canvas_rect> clip = {}) {
      REQUIRE(list.fill_rect({0, 0, 4, 4}, {1, 1, 1, 1}, {view.ref(), sampler.ref(), clip}).ok());
    };
    append(a, first);
    append(b, first);
    append(a, first, rd::canvas_rect{0, 0, 2, 2});
    append(a, second);
    REQUIRE(list.batch_count() == 4);
    auto job = rd::canvas_request::begin(d, portable::standard(), texture_format::rgba8_unorm,
                                         {{0, 0}, {4, 4}}, list);
    REQUIRE(job.ok());
    auto before = latest->bind_groups;
    auto submits = latest->submits;
    bool done = false;
    for (int i = 0; i < 32 && !done; ++i) {
      if (auto layer = job.value().try_take(d)) {
        REQUIRE(layer->ok());
        done = true;
      }
      if (latest->submits != submits) {
        impl::latest_commands->safe = true;
        submits = latest->submits;
      }
      root.poll();
    }
    REQUIRE(done);
    CHECK(latest->bind_groups - before == 3);
    rd::canvas_cache cache;
    auto frame = [&](float x, bool flip, auto& sampler, bool solid = false) -> rd::canvas_layer {
      rd::canvas_list next;
      rd::canvas_vertex vertices[] = {{{x, 0}, {}}, {{1, 0}, {}}, {{0, 1}, {}}};
      std::uint32_t indices[]{0, flip ? 2u : 1u, flip ? 1u : 2u};
      rd::canvas_state state{};
      if (!solid)
        state = {a.ref(), sampler.ref(), {}};
      REQUIRE(next.append(vertices, indices, state).ok());
      auto request = rd::canvas_request::begin(d, portable::standard(), texture_format::rgba8_unorm,
                                               {{0, 0}, {4, 4}}, next, {.cache = &cache})
                         .value();
      for (int i = 0; i < 32; ++i) {
        root.poll();
        if (auto layer = request.try_take(d)) {
          REQUIRE(layer->ok());
          return std::move(*layer).value();
        }
        if (latest->submits != submits) {
          impl::latest_commands->safe = true;
          submits = latest->submits;
        }
      }
      FAIL("画布准备未完成");
    };
    frame(0, false, first);
    auto buffers = latest->buffers;
    auto bytes = latest->buffer_upload_bytes;
    frame(0, false, first);
    CHECK(latest->buffer_upload_bytes == bytes);
    CHECK(latest->buffers == buffers);
    frame(1, false, first);
    CHECK(latest->buffer_upload_bytes == bytes + 96);
    frame(1, true, first);
    CHECK(latest->buffer_upload_bytes == bytes + 108);
    CHECK(latest->buffers == buffers);
    CHECK(latest->bind_groups - before == 4);
    {
      auto held = frame(1, true, first);
      frame(2, true, second);
      CHECK(latest->buffers == buffers + 1);
      CHECK(latest->bind_groups - before == 5);
      bytes = latest->buffer_upload_bytes;
      frame(1, true, second);
      CHECK(latest->buffer_upload_bytes == bytes);
    }
    cache = {};
    frame(1, true, second);
    CHECK(latest->buffers == buffers + 2);
    CHECK(latest->bind_groups - before == 6);
    // 图层与图都已销毁，提交仍未完成时不能写回旧页。
    cache = {};
    impl::simulated_commands* reading{};
    {
      auto layer = frame(0, false, first, true);
      rd::pipeline_definition recipe;
      recipe.add(rd::requirement::required, [layer](const auto&) { return layer; });
      recipe.add_texture_readback("read", layer.color());
      auto built = recipe.instantiate(d)
                       .value()
                       .build(d, {1, 1, 1, 4, 4, texture_format::rgba8_unorm})
                       .value();
      granit::render_graph::execution exec(std::move(built.plan));
      REQUIRE(exec.begin(d).ok());
      for (unsigned i = 0; i < 16; ++i) {
        root.poll();
        if (exec.poll(d).value()) {
          reading = impl::latest_commands;
          REQUIRE(exec.submit(d).value().accepted());
          submits = latest->submits;
          break;
        }
      }
      REQUIRE(reading);
    }
    buffers = latest->buffers;
    {
      rd::canvas_list changed;
      rd::canvas_vertex vertices[] = {{{2, 0}, {}}, {{1, 0}, {}}, {{0, 1}, {}}};
      std::uint32_t indices[]{0, 1, 2};
      REQUIRE(changed.append(vertices, indices).ok());
      auto pending = rd::canvas_request::begin(d, portable::standard(), texture_format::rgba8_unorm,
                                               {{0, 0}, {4, 4}}, changed, {.cache = &cache});
      REQUIRE(pending.ok());
      root.poll();
      CHECK(latest->buffers == buffers + 1);
    }
    reading->safe = true;
    root.poll();
    buffers = latest->buffers;
    frame(2, false, first, true);
    CHECK(latest->buffers == buffers);
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("拾取拒绝损坏编号，区分背景、失败和提交后换代", "[standard_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto peer = open_ready(root);
    auto d = open_ready(root);
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16}};
    shader_member members[] = {{"tint", 0, 0, 0, 16, 16}};
    reflected_entry entries[] = {{"main", shader_stage::fragment, bindings, members}};
    reflected_entry vs[] = {{"main", shader_stage::vertex}},
                    fs[] = {{"main", shader_stage::fragment}};
    shader_artifact code[] = {
        {"sample", portable::artifact("sample", granit::gpu::shader_format::spirv).code,
         shader_reflection::create(entries).value()},
        {"pick_vertex", portable::artifact("pick_vertex", granit::gpu::shader_format::spirv).code,
         shader_reflection::create(vs).value()},
        {"canvas_solid", portable::artifact("canvas_solid", granit::gpu::shader_format::spirv).code,
         shader_reflection::create(fs).value()}};
    auto lib = shader_library::load(code).value();
    rd::parameter_desc fields[] = {
        {caors::guid::from_bytes({1}), "color", "tint", caors::vec4{1, 0, 0, 1}}};
    rd::material_instance material(rd::material_template::create({.family = "m",
                                                                  .library = lib,
                                                                  .shader = "sample",
                                                                  .entry = "main",
                                                                  .binding = 0,
                                                                  .parameters = fields})
                                       .value());
    auto wrong_device = material.prepare(d).value();
    REQUIRE(material.try_publish(peer, wrong_device)->error() ==
            rd::material_issue::device_mismatch);
    CHECK(material.try_publish(d, wrong_device)->error() == rd::material_issue::stale);
    auto candidate = material.prepare(d).value();
    auto pending = d.request_buffer({36, buffer_usage::vertex | buffer_usage::copy_dst});
    auto submitted = latest->submits;
    for (int i = 0; i < 12 && latest->submits == submitted; ++i) {
      root.poll();
      REQUIRE_FALSE(material.try_publish(d, candidate));
      CHECK(material.current(d).error() == rd::material_issue::not_ready);
    }
    REQUIRE(latest->submits == submitted + 1);
    impl::latest_commands->safe = true;
    root.poll();
    auto published = material.try_publish(d, candidate);
    REQUIRE(published);
    REQUIRE(published->ok());
    CHECK(published->value().revision() == material.revision());
    published.reset();
    CHECK(material.try_publish(d, candidate)->error() == rd::material_issue::stale);
    auto owner = rd::geometry_buffer::adopt(d, std::move(*pending.try_take()).value()).value();
    auto encoder = d.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(owner.ref(), 0, 36).ok());
    auto clear = std::move(encoder).finish().value();
    REQUIRE(d.default_queue().submit(clear).observer);
    impl::latest_commands->safe = true;
    root.poll();
    rd::vertex_stream streams[] = {{owner, 0, 12}};
    rd::vertex_attribute attrs[] = {{0, 0, 0, vertex_format::float3}};
    rd::primitive parts[] = {{rd::geometry::create(d, 3, streams, attrs).value(), 0, 3, 0}};
    rd::object item;
    item.bounds = caors::math::sphere{{0, 0, 0}, 1};
    item.levels = {{0, rd::mesh::create(d, parts, 1).value()}};
    item.materials = {material.current(d).value()};
    rd::scene world(1);
    auto id = world.replace({1, 0}, {&item, 1}).value().front();
    rd::visibility camera;
    caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                 {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
    REQUIRE(camera.consume(world.publish().value(), clip, {0, 0, 10}).ok());
    auto list = rd::draw_list::collect(d, camera).value();
    caors::math::mat4_t<float> vp{1.f};
    REQUIRE(rd::pick_request::begin(peer, lib, list, vp, {1, 1}, {}).error() ==
            rd::pick_issue::device_mismatch);
    auto background = rd::pick_request::begin(d, lib, {}, vp, {1, 1}, {}).value();
    REQUIRE_FALSE(background.try_take(d, world)->value());
    auto wrong = rd::pick_request::begin(d, lib, list, vp, {1, 1}, {}).value();
    CHECK(wrong.try_take(peer, world)->error() == rd::pick_issue::device_mismatch);
    for (unsigned mode = 0; mode < 5; ++mode) {
      CAPTURE(mode);
      auto job = rd::pick_request::begin(d, lib, list, vp, {1, 1}, {}).value();
      bool read = false;
      for (int i = 0; i < 32 && !read; ++i) {
        auto before = latest->submits;
        REQUIRE_FALSE(job.try_take(d, world));
        if (latest->submits != before) {
          auto* op = impl::latest_commands;
          op->safe = true;
          if (op->output) {
            read = true;
            std::byte bytes[] = {std::byte{1}, std::byte{}, std::byte{}, std::byte{}};
            if (mode == 0)
              bytes[0] = std::byte{};
            if (mode == 2)
              bytes[3] = std::byte{255};
            if (mode != 3)
              op->output->copy(bytes);
            if (mode == 4)
              REQUIRE(world.replace({2, 0}, {&item, 1}).ok());
          }
        }
        root.poll();
      }
      REQUIRE(read);
      auto hit = job.try_take(d, world);
      REQUIRE(hit);
      if (mode == 0)
        CHECK_FALSE(hit->value());
      if (mode == 1)
        CHECK(hit->value() == id);
      if (mode == 2)
        CHECK(hit->error() == rd::pick_issue::invalid_id);
      if (mode == 3)
        CHECK(hit->error() == rd::pick_issue::readback_failed);
      if (mode == 4)
        CHECK(hit->error() == rd::pick_issue::stale_object);
    }
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("字形上传按整批发布，同键不允许改写覆盖率", "[standard_device]") {
  namespace rd = granit::rendering;
  using enum rd::text_issue;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    REQUIRE(rd::text_atlas::create(d, {2, 5, 1}).failed());
    REQUIRE(rd::text_atlas::create(d, {UINT32_MAX, UINT32_MAX, 1}).failed());
    auto atlas = rd::text_atlas::create(d, {4, 4, 1}).value();
    std::byte pixels[5]{};
    rd::glyph_bitmap data[] = {{{1, 0}, 2, 2, -1, 2, 3, pixels}, {{1, 1}, 0, 0, 0, 0}};
    rd::canvas_list list;
    rd::positioned_glyph run[] = {{{1, 0}, {1, 2}}, {{1, 1}, {4, 2}}, {{2, 0}, {5, 2}}};
    REQUIRE(atlas.upload(peer, data).error().reason == device_mismatch);
    data[0].row_bytes = SIZE_MAX;
    REQUIRE(atlas.upload(d, data).error().reason == invalid_parameter);
    data[0].row_bytes = 3;
    {
      auto abandoned = atlas.upload(d, data);
      REQUIRE(abandoned.ok());
      REQUIRE(atlas.upload(d, data).error().reason == busy);
    }
    auto job = atlas.upload(d, data).value();
    REQUIRE(atlas.append_to(list, run).error().key == data[0].key);
    auto complete = [&](rd::glyph_upload& request, bool fail) {
      impl::latest_commands = nullptr;
      for (int i = 0; i < 12; ++i) {
        root.poll();
        auto done = request.try_take(d);
        if (done)
          return *done;
        if (impl::latest_commands) {
          impl::latest_commands->safe = true;
          impl::latest_commands->invalid = fail;
          impl::latest_commands = nullptr;
        }
      }
      FAIL("上传未终止");
    };
    REQUIRE(complete(job, false).ok());
    REQUIRE(job.try_take(d)->error().reason == stale);
    REQUIRE(atlas.append_to(list, run).error().key == run[2].key);
    REQUIRE(list.batch_count() == 0);
    REQUIRE(atlas.append_to(list, std::span(run).first(2)).ok());
    REQUIRE(list.batch_count() == 1);
    run[1].density = 0;
    REQUIRE(atlas.append_to(list, std::span(run).first(2)).error().reason == invalid_parameter);
    pixels[2] = std::byte{1};
    auto repeat = atlas.upload(d, data).value();
    REQUIRE(repeat.try_take(d)->ok());
    pixels[3] = std::byte{1};
    REQUIRE(atlas.upload(d, data).error().reason == conflict);
    data[0].key.font_key = 2;
    REQUIRE(atlas.upload(d, data).error().reason == budget);
    auto other = rd::text_atlas::create(d, {4, 4, 1}).value();
    auto failed = other.upload(d, data).value();
    REQUIRE(complete(failed, true).error().reason == upload_failed);
    run[1].density = 1;
    REQUIRE(other.append_to(list, std::span(run).subspan(1, 1)).error().reason == missing);
    REQUIRE(other.append_to(list, std::span(run).last(1)).error().reason == missing);
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
