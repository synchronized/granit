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
  REQUIRE(denied.begin(d, {}, 64).error() == rg::issue::budget_exceeded);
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
  CHECK(run.submit(d).value().status == submit_status::rejected_consumed);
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
