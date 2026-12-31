// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

TEST_CASE("固定导入由图保活，动态槽不能重绑或别名", "[graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  auto d = open_ready(root);
  texture_desc desc{4, 4, 1, 1, texture_format::rgba8_unorm, texture_usage::render_attachment};
  auto pending = d.request_texture(desc);
  root.poll();
  auto image = std::make_shared<texture>(std::move(*pending.try_take()).value());
  auto ref = image->ref();
  {
    rg::builder b;
    auto fixed = b.import_texture("fixed", desc, image).value();
    auto dynamic = b.import_texture("dynamic", desc).value();
    auto pass = b.add_pass("read").value();
    REQUIRE(b.read(pass, fixed.initial()).ok());
    REQUIRE(b.read(pass, dynamic.initial()).ok());
    auto graph = std::move(b).finish().value();
    image.reset();
    REQUIRE(d.contains(ref));
    rg::binding duplicate[] = {{fixed, ref}}, alias[] = {{dynamic, ref}};
    CHECK(graph.validate_imports(d, {}).error() == rg::issue::missing_binding);
    CHECK(graph.validate_imports(d, duplicate).error() == rg::issue::duplicate_binding);
    CHECK(graph.validate_imports(d, alias).error() == rg::issue::alias);
    rg::execution exec(graph.compile().value());
    rg::diagnostic where;
    CHECK(exec.begin(d, {}, UINT64_MAX, &where).error() == rg::issue::missing_binding);
    CHECK(where.resource_name == "dynamic");
    CHECK(exec.begin(d, duplicate, UINT64_MAX, &where).error() == rg::issue::duplicate_binding);
    CHECK(where.resource_name == "fixed");
    CHECK(exec.begin(d, alias, UINT64_MAX, &where).error() == rg::issue::alias);
    CHECK(where.resource_name == "dynamic");
  }
  CHECK_FALSE(d.contains(ref));
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("后续图提交接纳不明不覆盖已接纳点，两批临时资源均保活至安全", "[graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  auto d = open_ready(root);
  rg::builder b;
  auto pass = b.add_pass("clear").value();
  auto buffer = b.create_buffer("temporary", 64, buffer_usage::copy_dst).value();
  auto out = b.write(pass, buffer, rg::write_mode::discard, {}, rg::coverage::full).value();
  rg::pass_observer tracked;
  REQUIRE(b.observe(pass, tracked).ok());
  REQUIRE(b.side_effect(pass).ok());
  REQUIRE(b.record(pass, out, [](const rg::version& dst, rg::recorder& r) {
             r.clear_buffer(dst, {0, 64});
           }).ok());
  rg::execution exec(std::move(b).finish().value().compile().value(),
                     rg::allocation_tracking::enabled);
  auto prepare = [&] {
    REQUIRE(exec.begin(d).ok());
    root.poll();
    REQUIRE(exec.poll(d).value());
    REQUIRE(impl::latest_commands->uses.size() == 1);
    return impl::latest_commands;
  };
#if GRANIT_ENABLE_GPU_PROFILING
  auto capture = d.start_profiling().value();
#endif
  auto* first = prepare();
  std::weak_ptr<impl::resource_record> first_use = first->uses.front().target;
  auto accepted = exec.submit(d).value();
  REQUIRE(accepted.observer);
  auto* second = prepare();
  std::weak_ptr<impl::resource_record> second_use = second->uses.front().target;
  CHECK(exec.reused() == 0);
  REQUIRE(exec.allocations().size() == 1);
  CHECK(exec.allocations()[0].reuse == rg::reuse_reason::in_flight);
  second->decision = impl::submission_evidence::indeterminate;
  auto result = exec.submit(d).value();
  CHECK(result.status == submit_status::indeterminate);
  CHECK(result.issue == submit_issue::admission_unknown);
  CHECK_FALSE(result.accepted());
  CHECK_FALSE(result.retry_after_poll());
  char report[256];
  CHECK(result.format_fault(report).starts_with("status=indeterminate issue=admission_unknown "));
  CHECK_FALSE(result.observer);
  CHECK(exec.allocations()[0].status == rg::allocation_status::allocated);
  CHECK(exec.submit(d).failed());
  REQUIRE(tracked.latest());
  CHECK(tracked.latest()->point() == accepted.observer->point());
  root.request_close();
  root.poll();
  CHECK_FALSE(root.close_status().drained());
  CHECK_FALSE(first_use.expired());
  CHECK_FALSE(second_use.expired());
#if GRANIT_ENABLE_GPU_PROFILING
  CHECK(d.profiling_statistics().pending_scopes == 2);
  CHECK_FALSE(d.capturing());
#endif
  first->safe = true;
  root.poll();
  CHECK(first_use.expired());
  CHECK_FALSE(second_use.expired());
  CHECK_FALSE(d.close_status().drained());
  second->safe = true;
  for (unsigned i = 0; i < 8; ++i)
    root.poll();
  CHECK(second_use.expired());
#if GRANIT_ENABLE_GPU_PROFILING
  profile_sample batch[2];
  REQUIRE(d.collect_profiles(batch).count == 2);
  CHECK(batch[0].capture == capture);
  CHECK(batch[0].submission == accepted.observer->point());
  CHECK(batch[0].execution != batch[1].execution);
  CHECK(batch[0].duration == std::chrono::nanoseconds{42});
  CHECK_FALSE(batch[1].submission);
  CHECK_FALSE(batch[1].duration);
  CHECK(d.profiling_statistics().pending_scopes == 0);
#endif
  CHECK(root.close_status().drained());
  CHECK(d.close_status().first_fault() == close_fault::admission_unknown);
}

TEST_CASE("图切换计划仅为匹配的临时纹理复用视图", "[graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto plan = [](unsigned width, unsigned mip) {
    rg::builder graph;
    texture_desc desc{
        width, 4, 1, 2, texture_format::rgba8_unorm, texture_usage::render_attachment};
    auto color = graph.create_texture("color", desc).value();
    auto value = graph.clear_texture("clear", color, mip).value();
    REQUIRE(graph.output(value).ok());
    return std::move(graph).finish().value().compile().value();
  };
  rg::execution run(plan(4, 0));
  auto draw = [&](bool cached_image, bool cached_view) {
    REQUIRE(run.begin(d).ok());
    CHECK(run.reused() == (cached_image ? 1u : 0u));
    if (!cached_image)
      root.poll();
    if (!cached_view) {
      REQUIRE_FALSE(run.poll(d).value());
      root.poll();
    }
    REQUIRE(run.poll(d).value());
    auto sent = run.submit(d).value();
    REQUIRE(sent.accepted());
    impl::latest_commands->safe = true;
    root.poll();
    REQUIRE(sent.observer->status()->ok());
  };
  draw(false, false);
  run.replace_plan(plan(4, 0));
  draw(true, true);
  run.replace_plan(plan(4, 1));
  draw(true, false);
  run.replace_plan(plan(8, 1));
  draw(false, false);
  run.reset();
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("切换计划按声明和退休状态复用临时分配", "[graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto plan = [](unsigned count, unsigned bytes, bool skip_first = false) {
    rg::builder b;
    for (unsigned i = 0; i < count; ++i) {
      auto name = i ? "second" : "first";
      auto temp = b.create_buffer(name, i ? 64 : bytes, buffer_usage::copy_dst).value();
      auto pass = b.add_pass(name).value();
      auto dst = b.write(pass, temp, rg::write_mode::discard, {}, rg::coverage::full).value();
      if (i || !skip_first)
        REQUIRE(b.side_effect(pass).ok());
      REQUIRE(b.record(pass, dst, [size = i ? 64u : bytes](const auto& v, rg::recorder& r) {
                 r.clear_buffer(v, {0, size});
               }).ok());
    }
    return std::move(b).finish().value().compile().value();
  };
  rg::execution run(plan(1, 64), rg::allocation_tracking::enabled);
  auto submit = [&](unsigned reused) {
    REQUIRE(run.allocations().empty());
    REQUIRE(run.begin(d).ok());
    CHECK(run.reused() == reused);
    root.poll();
    REQUIRE(run.poll(d).value());
    auto receipt = run.submit(d).value();
    REQUIRE(receipt.accepted());
    impl::latest_commands->safe = true;
    root.poll();
    REQUIRE(receipt.observer->status()->ok());
  };
  submit(0);
  run.replace_plan(plan(2, 64));
  submit(1);
  run.replace_plan(plan(2, 32));
  submit(1);
  run.replace_plan(plan(2, 32, true));
  submit(1);
  run.replace_plan(plan(2, 32));
  submit(1);
  run.replace_plan(plan(1, 32));
  submit(1);
  run.replace_plan(plan(1, 32));
  REQUIRE(run.begin(d).ok());
  REQUIRE(run.poll(d).value());
  auto sent = run.submit(d).value();
  auto* slow = impl::latest_commands;
  REQUIRE(sent.accepted());
  run.replace_plan(plan(1, 32));
  REQUIRE(run.begin(d).ok());
  CHECK(run.reused() == 0);
  CHECK(run.allocations()[0].reuse == rg::reuse_reason::in_flight);
  slow->safe = true;
  root.poll();
  run.replace_plan(plan(1, 32));
  submit(0);
  run.reset();
  root.request_close();
  for (int i = 0; i < 8 && !root.close_status().drained(); ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("图诊断区分前批失败、跨设备与预检拒绝", "[graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  auto device_a = open_ready(root);
  auto device_b = open_ready(root);
  rg::builder graph;
  auto pass = graph.add_pass("clear").value();
  auto data = graph.create_buffer("scratch", 16, buffer_usage::copy_dst).value();
  auto value = graph.write(pass, data, rg::write_mode::discard, {}, rg::coverage::full).value();
  REQUIRE(graph.output(value).ok());
  REQUIRE(graph
              .record(pass, value,
                      [](const auto& dst, rg::recorder& r) { r.clear_buffer(dst, {0, 16}); })
              .ok());
  rg::execution run(std::move(graph).finish().value().compile().value(),
                    rg::allocation_tracking::enabled);
  auto prepare = [&](const device& d, rg::reuse_reason expected) {
    REQUIRE(run.begin(d).ok());
    REQUIRE(run.allocations().size() == 1);
    CHECK(run.allocations()[0].reuse == expected);
    CHECK(run.allocations()[0].status == rg::allocation_status::pending);
    REQUIRE(run.begin(d).failed());
    CHECK(run.allocations()[0].reuse == expected);
    root.poll();
    REQUIRE(run.poll(d).value());
    CHECK(run.allocations()[0].status == rg::allocation_status::allocated);
  };
  prepare(device_a, rg::reuse_reason::no_previous);
  auto first = run.submit(device_a).value();
  REQUIRE(first.observer);
  impl::latest_commands->safe = true;
  root.poll();
  REQUIRE(first.observer->status()->ok());
  prepare(device_b, rg::reuse_reason::incompatible_device);
  auto second = run.submit(device_b).value();
  REQUIRE(second.observer);
  impl::latest_commands->invalid = true;
  root.poll();
  REQUIRE(second.observer->status()->failed());
  CHECK(device_b.close_status().first_fault() == close_fault::completion_failed);
  REQUIRE(run.begin(device_b).failed());
  CHECK(run.allocations()[0].reuse == rg::reuse_reason::incompatible_device);
  prepare(device_a, rg::reuse_reason::previous_failed);
  run.reset();
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("图执行在设备预算不足时回滚，在途资源不回池，完成后复用", "[graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  device_desc options{};
  options.budget.resources = 64;
  auto opening = root.request_device(options);
  latest->ready = latest->quiet = true;
  root.poll();
  auto d = std::move(*opening.try_take()).value();
  rg::pass_observer tracked, culled;
  auto build = [&](unsigned count,
                   rg::allocation_tracking tracking = rg::allocation_tracking::enabled) {
    rg::builder b;
    auto unused = b.add_pass("unused").value();
    auto temp = b.create_buffer("unused", 64, buffer_usage::copy_dst).value();
    REQUIRE(b.write(unused, temp, rg::write_mode::discard, {}, rg::coverage::full).ok());
    REQUIRE(b.observe(unused, culled).ok());
    for (unsigned i = 0; i < count; ++i) {
      auto name = i ? "second" : "first";
      auto p = b.add_pass(name).value();
      auto v = b.create_buffer(name, 64, buffer_usage::copy_dst).value();
      auto out = b.write(p, v, rg::write_mode::discard, {}, rg::coverage::full).value();
      REQUIRE(b.observe(p, tracked).ok());
      REQUIRE(b.side_effect(p).ok());
      REQUIRE(b.record(p, out, [](const rg::version& dst, rg::recorder& r) {
                 r.clear_buffer(dst, {0, 64});
               }).ok());
    }
    return rg::execution(std::move(b).finish().value().compile().value(), tracking);
  };
  // 用相同的设备预算核对诊断开关不增加 GPU 分配，也不阻碍提前放弃后的释放。
  for (auto mode : {rg::allocation_tracking::disabled, rg::allocation_tracking::enabled}) {
    auto trial = build(1, mode);
    REQUIRE(trial.begin(d).ok());
    root.poll();
    REQUIRE(trial.poll(d).value());
    CHECK(trial.allocations().empty() == (mode == rg::allocation_tracking::disabled));
    CHECK(d.memory_usage().value().resources.backing == 64);
    trial.reset();
    root.poll();
    CHECK(d.memory_usage().value().resources.backing == 0);
  }
  auto denied = build(2);
  rg::diagnostic where;
  REQUIRE(denied.begin(d, {}, 64, &where).error() == rg::issue::budget_exceeded);
  CHECK(where.resource_name == "second");
  REQUIRE(denied.allocations().size() == 3);
  CHECK(denied.allocations()[1].status == rg::allocation_status::not_requested);
  CHECK(denied.allocations()[2].status == rg::allocation_status::budget_exceeded);
  REQUIRE(denied.begin(d).ok());
  root.poll();
  REQUIRE(denied.poll(d).error() == rg::issue::allocation_failed);
  REQUIRE(denied.allocations().size() == 3);
  CHECK(denied.allocations()[0].status == rg::allocation_status::unused);
  CHECK(denied.allocations()[1].status == rg::allocation_status::allocated);
  CHECK(denied.allocations()[2].status == rg::allocation_status::failed);
  CHECK(denied.allocations()[2].failure == request_issue::budget_limit);
  denied.reset();
  CHECK(denied.allocations().empty());
  root.poll();
  CHECK(d.memory_usage().value().resources.backing == 0);
  auto run = build(1);
  REQUIRE(run.begin(d).ok());
  root.poll();
  REQUIRE(run.poll(d).value());
  CHECK_FALSE(tracked.latest());
  auto first = run.submit(d).value();
  REQUIRE(first.observer);
  REQUIRE(tracked.latest());
  CHECK_FALSE(tracked.latest()->status());
  CHECK_FALSE(culled.latest());
  auto* slow = impl::latest_commands;
  REQUIRE(run.begin(d).ok());
  CHECK(run.reused() == 0);
  root.poll();
  CHECK(run.poll(d).error() == rg::issue::allocation_failed);
  CHECK(d.memory_usage().value().resources.in_flight == 64);
  slow->safe = true;
  root.poll();
  REQUIRE(first.observer->status()->ok());
  REQUIRE(run.begin(d).ok());
  root.poll();
  REQUIRE(run.poll(d).value());
  auto second = run.submit(d).value();
  impl::latest_commands->safe = true;
  root.poll();
  REQUIRE(second.observer->status()->ok());
  REQUIRE(run.begin(d).ok());
  CHECK(run.reused() == 1);
  CHECK(d.memory_usage().value().resources.backing == 64);
  REQUIRE(run.poll(d).value());
  impl::latest_commands->decision = impl::submission_evidence::rejected_consumed;
  auto rejected = run.submit(d).value();
  CHECK(rejected.status == submit_status::rejected_consumed);
  CHECK_FALSE(rejected.retry_after_poll());
  CHECK(run.submit(d).failed());
  CHECK(tracked.latest()->point() == second.observer->point());
  CHECK_FALSE(culled.latest());
  root.poll();
  CHECK(d.memory_usage().value().resources.backing == 0);
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("图只合并连续且逐槽同组的绘制，切换管线保持绘制顺序", "[graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto take = [&](auto request) {
      root.poll();
      auto ready = request.try_take();
      REQUIRE(ready);
      REQUIRE(ready->ok());
      return std::move(*ready).value();
    };
    auto group = take(d.request_bind_group_layout({}));
    auto common = take(d.request_bind_group(group.ref(), {}));
    auto a = take(d.request_bind_group(group.ref(), {}));
    auto b = take(d.request_bind_group(group.ref(), {}));
    REQUIRE(a.ref() != b.ref());
    bind_group_layout_ref slots[]{group.ref(), group.ref()};
    auto layout = take(d.request_pipeline_layout(slots));
    auto vs = take(d.request_shader_module(portable::program("sample")->vertex->code));
    auto fs = take(d.request_shader_module(portable::program("sample")->fragment->code));
    graphics_pipeline_desc desc{layout.ref(), {vs.ref(), "main"}, {fs.ref(), "main"}};
    desc.depth = {compare_mode::less, true};
    auto first = take(d.request_graphics_pipeline(desc));
    desc.depth = {compare_mode::greater, true};
    auto second = take(d.request_graphics_pipeline(desc));

    rg::builder graph;
    auto pass = graph.add_pass("opaque").value();
    auto output = [&](const char* name, texture_format format) {
      auto slot = graph.create_texture(name, {4, 4, 1, 1, format, texture_usage::render_attachment})
                      .value();
      return graph
          .write(pass, slot, rg::write_mode::discard, texture_view_desc{0, 1, 0, 1},
                 rg::coverage::full)
          .value();
    };
    auto color = output("color", texture_format::rgba8_unorm);
    auto depth = output("depth", texture_format::depth32_float);
    rg::draw_bindings x{common.ref(), a.ref()}, y{common.ref(), b.ref()};
    REQUIRE(graph.side_effect(pass).ok());
    REQUIRE(
        graph
            .record(pass, std::pair{color, depth},
                    [x, y, p = first.ref(), q = second.ref()](const auto& out, rg::recorder& r) {
                      rg::opaque_draw draws[]{{p, x, 3}, {q, x, 3}, {q, y, 3}, {p, x, 3}};
                      r.draw_opaque(out.first, out.second, draws);
                    })
            .ok());
    rg::execution exec(std::move(graph).finish().value().compile().value());
    for (bool profile : {false, true}) {
#if GRANIT_ENABLE_GPU_PROFILING
      if (profile)
        REQUIRE(d.start_profiling({true, false, false}).ok());
#else
      if (profile)
        break;
#endif
      REQUIRE(exec.begin(d).ok());
      bool ready = false;
      for (int i = 0; i < 8 && !ready; ++i) {
        root.poll();
        ready = exec.poll(d).value();
      }
      REQUIRE(ready);
      const auto& uses = impl::latest_commands->uses;
      using enum impl::access_kind;
      REQUIRE(uses.size() == 7);
      CHECK(uses[0].kind == clear_attachment);
      CHECK(uses[0].depth_load == attachment_load::clear);
      for (auto i : {3, 5}) {
        CHECK(uses[i].kind == load_attachment);
        CHECK(uses[i].depth_load == attachment_load::load);
      }
      for (auto i : {1, 2, 4, 6})
        CHECK(uses[i].kind == draw);
      CHECK(uses[1].target != uses[2].target);
      CHECK(uses[2].target == uses[4].target);
      CHECK(uses[1].target == uses[6].target);
      CHECK(uses[0].groups != uses[3].groups);
      CHECK(uses[0].groups == uses[5].groups);
      auto receipt = exec.submit(d).value();
      REQUIRE(receipt.observer);
      impl::latest_commands->safe = true;
      root.poll();
      REQUIRE(receipt.observer->status()->ok());
#if GRANIT_ENABLE_GPU_PROFILING
      profile_sample samples[4];
      CHECK(d.collect_profiles(samples).count == (profile ? 3 : 0));
#endif
    }
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("图提交拒绝尺寸不匹配和已取消的窗口图像，拒绝后仍可提交", "[graph]") {
  namespace rg = granit::render_graph;
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  {
    auto d = open_ready(root);
    auto take = [&](auto request) {
      root.poll();
      auto ready = request.try_take();
      REQUIRE(ready);
      REQUIRE(ready->ok());
      return std::move(*ready).value();
    };
    auto window = root.create_surface(surface_source::canvas("#target")).value();
    auto caps = d.query_surface(window.ref()).value();
    auto desc = caps.recommend({32, 16}).value();
    auto other = root.create_surface(surface_source::canvas("#other")).value();
    auto mismatch = take(d.request_swapchain(other.ref(), desc));
    std::optional<pixel_extent> output;
    SECTION("默认目标与输入同尺寸") {}
    SECTION("显式放大时校验目标尺寸") { output = pixel_extent{127, 63}; }
    auto chain = take(d.request_swapchain(
        window.ref(), caps.recommend(output.value_or(pixel_extent{64, 32})).value()));
    constexpr binding_layout fields[] = {
        {0, binding_kind::texture, shader_stage::fragment},
        {1, binding_kind::uniform_buffer, shader_stage::fragment, 16}};
    auto group = take(d.request_bind_group_layout(fields));
    bind_group_layout_ref layouts[] = {group.ref()};
    auto layout = take(d.request_pipeline_layout(layouts));
    auto vs = take(d.request_shader_module(portable::program("sample")->vertex->code));
    auto fs = take(d.request_shader_module(portable::program("sample")->fragment->code));
    graphics_pipeline_desc pd{layout.ref(), {vs.ref(), "main"}, {fs.ref(), "main"}};
    auto pipeline = take(d.request_graphics_pipeline(pd));
    texture_desc source{64,
                        32,
                        1,
                        1,
                        texture_format::rgba8_unorm,
                        texture_usage::sampled | texture_usage::copy_dst};
    auto input = std::make_shared<texture>(take(d.request_texture(source)));
    auto upload = d.create_upload_batch().value();
    std::array<std::byte, 64 * 32 * 4> bytes{};
    REQUIRE(upload.upload_texture(input->ref(), {0, 0, 0, 0, 64, 32}, {0, 256}, bytes).ok());
    auto cmd = std::move(upload).finish().value();
    REQUIRE(d.default_queue().submit(cmd).observer);
    impl::latest_commands->safe = true;
    root.poll();
    rg::builder graph;
    auto color = graph.import_texture("color", source, input).value().initial();
    auto pass = graph.add_pass("present").value();
    REQUIRE(graph.read(pass, color).ok());
    REQUIRE(graph.side_effect(pass).ok());
    REQUIRE(
        graph
            .record(pass, color,
                    [p = pipeline.ref(), g = group.ref(), output](const auto& v, rg::recorder& r) {
                      r.draw_to_surface(v, p, g, {}, output);
                    })
            .ok());
    rg::execution exec(std::move(graph).finish().value().compile().value());
    REQUIRE(exec.begin(d).ok());
    bool ready = false;
    for (int i = 0; i < 8 && !ready; ++i) {
      root.poll();
      ready = exec.poll(d).value();
    }
    REQUIRE(ready);
    auto wrong = mismatch.try_acquire().value();
    CHECK(exec.submit(d).error() == rg::issue::invalid_execution);
    CHECK(exec.submit(d, wrong).error() == rg::issue::incompatible_resource);
    CHECK_FALSE(wrong.empty());
    wrong.cancel();
    CHECK(exec.submit(d, wrong).error() == rg::issue::expired_resource);
    root.poll();
    auto image = chain.try_acquire().value();
    auto receipt = exec.submit(d, image);
    REQUIRE(receipt.ok());
    REQUIRE(receipt.value().observer);
    impl::latest_commands->safe = true;
    REQUIRE(chain.present(image, receipt.value().observer->point()).error.ok());
    CHECK(image.configuration().failed());
    CHECK(exec.submit(d, image).failed());
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
