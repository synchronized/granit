// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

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
      advance([&] {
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
    auto collect = [&] {
      return std::make_shared<const rd::draw_list>(rd::draw_list::collect(d, camera).value());
    };
    rd::detail::shadow_draw_source shared{camera, collect()};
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
    rd::detail::shadow_draw_source mixed{camera, collect()};
    REQUIRE(mixed.draws->packets().size() == 2);
    CHECK_FALSE(mixed.reusable(camera));
    CHECK(mixed.draws->packets().back().binding.alpha() == rd::alpha_mode::blend);
  }
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
