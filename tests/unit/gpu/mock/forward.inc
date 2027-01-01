// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

TEST_CASE("Forward 存储有界且不会覆盖旧配方或命令引用的实例流", "[standard_device]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    granit::rendering::detail::forward_pool pool;
    auto first = pool.take(d, upload_policy::completed);
    auto second = pool.take(d, upload_policy::completed);
    REQUIRE(first);
    REQUIRE(second);
    CHECK_FALSE(pool.take(d, upload_policy::completed));
    CHECK_FALSE(pool.take(d, upload_policy::queued));
    pool.set_budget(1024);
    auto extra = pool.take(d, upload_policy::queued);
    REQUIRE(extra);
    CHECK(extra->limit == 1024);
    extra->desc.size = 1024;
    pool.set_budget(512);
    CHECK_FALSE(pool.slots[2]);
    REQUIRE(extra->desc.size == 1024);
    pool.set_budget(0);
    CHECK_FALSE(pool.take(d, upload_policy::queued));
    extra.reset();
    pool.set_budget(512);
    CHECK_FALSE(pool.take(d, upload_policy::completed));
    CHECK(pool.take(d, upload_policy::queued));
    constexpr auto usage = buffer_usage::copy_dst | buffer_usage::vertex;
    first->desc = {256, usage};
    auto request = d.request_buffer(first->desc);
    root.poll();
    first->buffer = std::move(*request.try_take()).value();
    CHECK(first->fits({128, usage}));
    CHECK_FALSE(first->fits({124, usage}));
    CHECK_FALSE(first->fits({260, usage}));
    CHECK_FALSE(first->fits({256, buffer_usage::copy_dst}));
    auto ref = first->buffer.ref();
    auto encoder = d.create_command_encoder().value();
    std::array<std::byte, 128> bytes{};
    REQUIRE(encoder.upload_buffer(ref, 0, bytes).ok());
    first.reset();
    CHECK_FALSE(pool.take(d, upload_policy::completed));
    auto commands = std::move(encoder).finish().value();
    CHECK_FALSE(pool.take(d, upload_policy::completed));
    impl::latest_commands->safe = false;
    REQUIRE(d.default_queue().submit(commands).accepted());
    root.poll();
    CHECK_FALSE(pool.take(d, upload_policy::completed));
    impl::latest_commands->safe = true;
    root.poll();
    auto recycled = pool.take(d, upload_policy::completed);
    REQUIRE(recycled);
    CHECK(recycled->buffer.ref() == ref);
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("Forward 按连续材质拆批，复用管线并区分镜像绕序", "[standard_device]") {
  namespace rd = granit::rendering;
  using enum granit_tests::arrangement;
  auto order = GENERATE(grouped, alternating, mirrored);
  auto root = create_instance().value();
  {
    constexpr auto light_size = rd::forward_lighting::rows * sizeof(caors::vec4);
    constexpr auto total = 32 * 128 + light_size;
    auto combined = GENERATE(false, true);
    auto d = open_ready(root, combined ? total : total - 1);
    bool scene_upload = false;
    auto advance = [&](auto ready) {
      auto submits = latest->submits;
      // 每批独立推进模块和管线请求，命中缓存也需要发布句柄。
      for (unsigned i = 0; i < 16 + 4 * 32; ++i) {
        if (ready())
          return;
        if (submits != latest->submits) {
          if (scene_upload) {
            const auto& uses = impl::latest_commands->uses;
            REQUIRE(uses.size() == 2);
            CHECK((uses[0].target == uses[1].target) == combined);
            CHECK(uses[0].size == light_size);
            CHECK(uses[1].offset == (combined ? light_size : 0));
            CHECK(uses[1].size == 32 * 128);
            scene_upload = false;
          }
          impl::latest_commands->safe = true;
          submits = latest->submits;
        }
        root.poll();
      }
      FAIL("Forward 请求未就绪");
    };
    auto list = granit_tests::forward_scene(d, order, advance);
    REQUIRE(list.packets().size() == 32);
    auto batches = list.batches(UINT32_MAX).value();
    REQUIRE(batches.size() == (order == grouped ? 2u : 32u));
    for (const auto& batch : batches)
      CHECK(batch.count == (order == grouped ? 16u : 1u));
    if (order == grouped) {
      auto split = list.batches(10).value();
      REQUIRE(split.size() == 4);
      CHECK(split[0].count == 10);
      CHECK(split[1].count == 6);
      CHECK(split[2].first == 16);
      CHECK(split[2].count == 10);
      CHECK(split[3].count == 6);
    }
    const auto lights = rd::forward_lighting::pack({0, 0, 3}, {}).value();
    auto prepare = [&](rd::scene_options options) {
      return rd::opaque_request::begin_scene(d, list, texture_format::rgba8_unorm, lights,
                                             caors::math::mat4_t<float>{1.f}, portable::standard(),
                                             options);
    };
    CHECK(prepare({.vertex = "missing_vertex"}).failed());
    CHECK(prepare({.fragment = "missing_fragment"}).failed());
    CHECK(prepare({.instance_budget = 32 * 128 - 1}).error() ==
          rd::material_issue::allocation_failed);
    const auto pipelines = impl::pipeline_creations;
    const auto modules = impl::module_creations;
    std::optional<rd::forward_opaque> previous;
    for (unsigned frame = 0; frame < 2; ++frame) {
      scene_upload = true;
      auto request =
          rd::opaque_request::begin_scene(d, list, texture_format::rgba8_unorm, lights,
                                          caors::math::mat4_t<float>{1.f}, portable::standard())
              .value();
      unsigned attempts = 0;
      advance([&] {
        ++attempts;
        auto ready = request.try_take(d);
        if (!ready)
          return false;
        if (ready->failed())
          FAIL("issue=" << int(ready->error()) << " modules=" << impl::module_creations - modules
                        << " pipeline=" << impl::pipeline_creations - pipelines
                        << " submits=" << latest->submits);
        previous.emplace(std::move(*ready).value());
        return true;
      });
      CAPTURE(frame, order);
      CHECK_FALSE(scene_upload);
      // 交替材质虽有 32 个批次，同布局只等待一组管线请求。
      CHECK(attempts < 16);
      CHECK(impl::pipeline_creations - pipelines == (order == mirrored ? 2u : 1u));
      CHECK(impl::module_creations - modules == 2);
      CHECK(latest->back_ccw == 1);
      CHECK(latest->back_cw == (order == mirrored ? 1u : 0u));
    }
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

auto scene_progress(instance& root) {
  return [&root](auto ready) {
    auto submits = latest->submits;
    for (int i = 0; i < 32; ++i) {
      if (ready())
        return;
      if (latest->submits != submits) {
        impl::latest_commands->safe = true;
        submits = latest->submits;
      }
      root.poll();
    }
    FAIL("场景资源准备超时");
  };
}

TEST_CASE("场景等长更新替换材质与驻留网格，保留旧绘制版本", "[rendering_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto list =
        granit_tests::forward_scene(d, granit_tests::arrangement::grouped, scene_progress(root));
    auto& first = list.packets().front();
    auto& last = list.packets().back();
    REQUIRE(first.binding.group() != last.binding.group());
    auto mesh = rd::mesh::create(d, first.part.source).value();
    rd::object item;
    item.levels = {{0, mesh}, {5, {}}};
    item.materials = {first.binding};
    rd::scene world(2);
    auto id = world.replace({1, 0}, {&item, 1}).value().front();
    auto old = world.publish().value();
    item.levels = {{0, {}}, {5, mesh}};
    item.materials = {last.binding};
    rd::change edit{rd::operation::update, id, item};
    REQUIRE(world.apply({1, 1}, {&edit, 1}).ok());
    auto current = world.publish().value();
    auto& before = old.objects().front().value;
    auto& after = current.objects().front().value;
    CHECK(before.levels.front().resident.has_value());
    CHECK_FALSE(before.levels.back().resident.has_value());
    CHECK(before.materials.front().group() == first.binding.group());
    CHECK_FALSE(after.levels.front().resident.has_value());
    CHECK(after.levels.back().resident.has_value());
    CHECK(after.materials.front().group() == last.binding.group());
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("跨帧分批跟随当前几何、绑定、绕序和可见对象，旧包独立", "[standard_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto list =
        granit_tests::forward_scene(d, granit_tests::arrangement::grouped, scene_progress(root));
    auto& first = list.packets().front();
    auto mesh = rd::mesh::create(d, first.part.source).value();
    std::array<rd::object, 4> items;
    for (auto& item : items) {
      item.levels = {{0, mesh}};
      item.bounds = caors::math::sphere{{0, 0, 0}, .1f};
      item.materials = {first.binding};
    }
    caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                 {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
    caors::vector<rd::draw_batch> batches;
    auto frame = [&](std::size_t count) {
      rd::visibility camera;
      REQUIRE(camera.consume(rd::snapshot::create(items).value(), clip, {}).ok());
      auto draws = rd::detail::draw_list_access::collect(d, camera, &batches).value();
      auto expected = draws.batches(UINT32_MAX).value();
      REQUIRE(batches.size() == count);
      REQUIRE(expected.size() == batches.size());
      for (std::size_t i = 0; i < batches.size(); ++i) {
        CHECK(batches[i].first == expected[i].first);
        CHECK(batches[i].count == expected[i].count);
      }
      return draws;
    };
    auto old = frame(1);
    auto storage = batches.data();
    items[1].world[3][0] = .25f;
    auto moved = frame(1);
    CHECK(batches.data() == storage);
    CHECK(moved.packets()[1].id != old.packets()[1].id);
    CHECK(moved.packets()[1].world[3][0] == .25f);
    CHECK(old.packets()[1].world[3][0] == 0);
    items[1].materials[0] = list.packets().back().binding;
    frame(3);
    frame(3);
    items[1].materials[0] = first.binding;
    frame(1);
    items[2].world[0][0] = -1;
    frame(3);
    items[2].world[0][0] = 1;
    items[0].bounds = caors::math::sphere{{5, 0, 0}, .1f};
    auto reduced = frame(1);
    REQUIRE(reduced.packets().size() == 3);
    CHECK(reduced.packets()[0].world[3][0] == .25f);
    items[0].bounds = items[1].bounds;
    frame(1);
    auto other =
        granit_tests::forward_scene(d, granit_tests::arrangement::grouped, scene_progress(root));
    items[3].levels[0].resident = rd::mesh::create(d, other.packets().front().part.source).value();
    frame(2);
    for (auto& item : items)
      item.levels[0].resident.reset();
    frame(0);

    // 同一绑定下的姿态变化只改实例采样。换到不同绑定时必须拆批。
    auto wait = [&](auto request) {
      using result = typename decltype(request.try_take(d))::value_type;
      std::optional<result> ready;
      scene_progress(root)([&] {
        ready = request.try_take(d);
        return ready.has_value();
      });
      REQUIRE(ready->ok());
      return std::move(*ready).value();
    };
    float vertices[9]{};
    rd::vertex_data streams[] = {{std::as_bytes(std::span(vertices)), 12}};
    rd::vertex_attribute fields[] = {{0, 0, 0, vertex_format::float3}};
    rd::skin_vertex skin[3]{};
    for (auto& v : skin)
      v = {{0, 0, 0, 0}, {1, 0, 0, 0}};
    auto geo = wait(rd::geometry_upload_request::begin(d, {3, streams, fields, {}, skin}).value());
    auto skinned = rd::mesh::create(d, geo).value();
    caors::mat4 joint{1.f};
    rd::palette_matrices views[] = {{&joint, 1}, {&joint, 1}};
    auto poses = wait(rd::palette_batch_request::begin(d, views).value());
    for (auto& item : items) {
      item.levels[0].resident = skinned;
      item.pose = poses[0];
    }
    auto rest = frame(1);
    items[1].pose = poses[0].interpolate(poses[1], .5f).value();
    auto animated = frame(1);
    CHECK(rest.packets()[1].pose == poses[0]);
    CHECK(animated.packets()[1].pose == items[1].pose);
    items[1].pose = wait(rd::palette_request::begin(d, views[0]).value());
    frame(3);
    items[1].pose = poses[1];
    frame(1);
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("阴影只共享同一快照中顺序和驻留级匹配的不透明绘制包", "[standard_device]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto advance = scene_progress(root);
    auto list = granit_tests::forward_scene(d, granit_tests::arrangement::grouped, advance);
    auto& packet = list.packets().front();
    auto mesh = rd::mesh::create(d, packet.part.source).value();
    rd::object items[2];
    for (auto& item : items) {
      item.levels = {{0, mesh}, {5, mesh}};
      item.materials = {packet.binding};
    }
    items[0].bounds = caors::math::sphere{{-.5f, 0, 0}, .1f};
    items[1].bounds = caors::math::sphere{{.5f, 0, 0}, .1f};
    caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 0}, {{0, 1, 0}, 1},
                                 {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
    auto source = rd::snapshot::create(items).value();
    rd::visibility camera, layer;
    REQUIRE(camera.consume(source, clip, {}).ok());
    REQUIRE(camera.visible().size() == 1);
    caors::vector<rd::draw_batch> batches;
    auto collect = [&] {
      auto draws = rd::detail::draw_list_access::collect(d, camera, &batches).value();
      return std::make_shared<const rd::draw_list>(std::move(draws));
    };
    rd::detail::shadow_draw_source shared{camera, collect(), batches};
    REQUIRE(shared.draws->packets().size() == 1);
    REQUIRE(layer.consume(source, clip, {}).ok());
    CHECK(shared.reusable(layer));
    REQUIRE(layer.consume(source, clip, {0, 0, 10}).ok());
    CHECK_FALSE(shared.reusable(layer));
    REQUIRE(layer.consume(rd::snapshot::create(items).value(), clip, {}).ok());
    CHECK_FALSE(shared.reusable(layer));
    // 数量不变，但从左边的对象换成了右边的对象。
    std::swap(clip.left.distance, clip.right.distance);
    REQUIRE(layer.consume(source, clip, {}).ok());
    REQUIRE(layer.visible().size() == 1);
    CHECK_FALSE(shared.reusable(layer));
    clip.left.distance = 1;
    REQUIRE(layer.consume(source, clip, {}).ok());
    REQUIRE(layer.visible().size() == 2);
    CHECK_FALSE(shared.reusable(layer));

    auto schema =
        rd::standard_surface::create(portable::standard(), rd::forward_inputs::basic).value();
    rd::material_instance transparent(schema);
    REQUIRE(
        rd::standard_surface::apply_full(transparent, {}, {.alpha = rd::alpha_mode::blend}).ok());
    auto candidate = transparent.prepare(d).value();
    advance([&] { return candidate.poll(d).value(); });
    transparent.publish(d, std::move(candidate)).value();
    items[1].materials = {transparent.current(d).value()};
    REQUIRE(camera.consume(rd::snapshot::create(items).value(), clip, {}).ok());
    rd::detail::shadow_draw_source mixed{camera, collect(), batches};
    CHECK(batches.empty());
    REQUIRE(mixed.draws->packets().size() == 2);
    CHECK_FALSE(mixed.reusable(camera));
    CHECK(mixed.draws->packets().back().binding.alpha() == rd::alpha_mode::blend);
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
