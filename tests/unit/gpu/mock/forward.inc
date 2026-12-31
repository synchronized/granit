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
