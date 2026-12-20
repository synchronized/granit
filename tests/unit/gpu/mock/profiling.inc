// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

namespace {
#if GRANIT_ENABLE_GPU_PROFILING
TEST_CASE("图裁剪与复用不受采集影响，每次物理通道只记一次", "[profile][graph]") {
  namespace rg = granit::render_graph;
  auto root = create_instance().value();
  auto d = open_ready(root);
  rg::builder graph;
  for (auto keep : {false, true}) {
    auto name = keep ? "visible" : "culled";
    auto pass = graph.add_pass(name).value();
    auto texture = graph
                       .create_texture(name, {4, 4, 1, 1, texture_format::rgba8_unorm,
                                              texture_usage::render_attachment})
                       .value();
    auto out = graph
                   .write(pass, texture, rg::write_mode::discard, texture_view_desc{0, 1, 0, 1},
                          rg::coverage::full)
                   .value();
    REQUIRE(
        graph.record(pass, out, [](const rg::version& v, rg::recorder& r) { r.clear_texture(v); })
            .ok());
    if (keep)
      REQUIRE(graph.side_effect(pass).ok());
  }
  rg::execution run(std::move(graph).finish().value().compile().value());
  std::uint64_t previous{};
  for (unsigned i = 0; i < 3; ++i) {
    if (i == 1)
      REQUIRE(d.start_profiling({true, false, false}).ok());
    REQUIRE(run.begin(d).ok());
    CHECK(run.reused() == (i ? 1 : 0));
    bool ready = false;
    for (int n = 0; n < 8 && !ready; ++n) {
      root.poll();
      auto step = run.poll(d);
      REQUIRE(step.ok());
      ready = step.value();
    }
    REQUIRE(ready);
    auto receipt = run.submit(d).value();
    REQUIRE(receipt.observer);
    impl::latest_commands->safe = true;
    root.poll();
    REQUIRE(receipt.observer->status()->ok());
    profile_sample sample[2];
    REQUIRE(d.collect_profiles(sample).count == (i ? 1 : 0));
    if (i) {
      CHECK(sample[0].kind == profile_kind::render);
      CHECK(std::string_view(sample[0].name.data()) == "visible");
      CHECK(sample[0].execution > previous);
      CHECK(sample[0].submission == receipt.observer->point());
      previous = sample[0].execution;
    }
  }
  run.reset();
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("满池停止后，交付与扣减间不能读到半更新统计", "[profile][lifecycle]") {
  impl::profile_state p;
  p.enabled = true;
  p.stats.capturing = true;
  p.ready = std::make_unique<profile_sample[]>(p.ready_limit);
  std::array<impl::measurements, impl::profile_state::block_limit + 1> work{};
  for (auto& w : work)
    w.owner = &p;
  for (unsigned i = 0; i < p.block_limit; ++i)
    REQUIRE(work[i].reserve(profile_kind::compute, "busy", true) == 1);
  REQUIRE_FALSE(work.back().reserve(profile_kind::compute, "skip", true));
  p.stop();
  CHECK(p.stats.skipped_scopes == 1);
  CHECK(p.stats.pending_scopes == p.block_limit);
  CHECK_FALSE(p.collect({}).has_more);
  work.front().publish({}, [&] {
    CHECK(p.stats.ready_samples == 1);
    CHECK(p.stats.pending_scopes == p.block_limit);
    // 单线程 Web 只能检查同一交付点的计数，线程竞争由原生契约测试覆盖。
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    bool acquired = true;
    std::thread([&] {
      acquired = p.mutex.try_lock();
      if (acquired)
        p.mutex.unlock();
    }).join();
    CHECK_FALSE(acquired);
#endif
  });
  for (auto& w : work)
    w.publish({});
  CHECK(p.stats.pending_scopes == 0);
  CHECK(p.stats.ready_samples == p.block_limit);
  CHECK(p.blocks == 0);
}

TEST_CASE("反序提交、回读交接与丢失不能提前发布或串代", "[profile][lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto q = gpu.default_queue();
  auto pending = gpu.request_buffer({256, buffer_usage::copy_dst});
  root.poll();
  auto target = std::move(*pending.try_take()).value();
  auto record = [&](std::string_view label) {
    auto e = gpu.create_command_encoder().value();
    {
      auto group = e.debug_scope(label);
      REQUIRE(e.clear_buffer(target.ref(), 0, 256).ok());
    }
    return std::move(e).finish().value();
  };
  auto a = gpu.start_profiling().value();
  auto older = record("old");
  auto* first = impl::latest_commands;
  REQUIRE(gpu.stop_profiling(a));
  auto b = gpu.start_profiling().value();
  auto newer = record("new");
  auto* second = impl::latest_commands;
  auto submitted = q.submit(newer);
  REQUIRE(submitted.observer);
  REQUIRE(q.submit(older).observer);
  CHECK(gpu.stop_profiling(b));
  second->safe = true;
  first->mapping = true;
  root.poll();
  profile_sample batch[2];
  REQUIRE(gpu.collect_profiles(batch).count == 1);
  CHECK(batch[0].capture == b);
  CHECK(batch[0].submission == submitted.observer->point());
  CHECK(gpu.profiling_statistics().pending_scopes == 1);
  first->lost = true;
  root.poll();
  CHECK(gpu.profiling_statistics().pending_scopes == 1);
  first->mapping = false;
  first->safe = true;
  root.poll();
  REQUIRE(gpu.collect_profiles(batch).count == 1);
  CHECK(batch[0].capture == a);
  CHECK_FALSE(batch[0].duration);
  CHECK(gpu.profiling_statistics().invalid_samples == 1);
  target.reset();
  root.request_close();
  for (unsigned i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
#endif
TEST_CASE("时间戳有效位、零值和多次回绕", "[lifecycle][profile]") {
  using namespace std::chrono_literals;
  impl::measurements a, b;
  CHECK_FALSE(impl::elapsed_ticks({&a, 7}, {&b, 8}, 64, 1, 10ns));
  CHECK_FALSE(impl::elapsed_ticks({nullptr, 7}, {nullptr, 8}, 64, 1, 10ns));
  CHECK(impl::elapsed_ticks({&a, 7}, {&a, 7}, 64, 1, 0ns) == 0ns);
  CHECK(impl::elapsed_ticks({&a, 254}, {&a, 2}, 8, 2, 20ns) == 8ns);
  CHECK_FALSE(impl::elapsed_ticks({&a, 254}, {&a, 2}, 8, 2, 512ns));
  CHECK_FALSE(impl::elapsed_ticks({&a, 13}, {&a, 5}, 64, 1, 30ns));
  CHECK_FALSE(impl::elapsed_ticks({&a, 0}, {&a, 12}, 0, 1, 30ns));
  CHECK_FALSE(impl::elapsed_ticks({&a, 0}, {&a, 255}, 8, 1, 1ns));
}
TEST_CASE("采集消费不重复，满队列、饱和与放弃分别结算", "[lifecycle][profile]") {
  impl::profile_state p;
  p.enabled = true;
  p.stats.capturing = true;
  p.id = {1, 2};
  p.ready = std::make_unique<profile_sample[]>(p.ready_limit);
  auto push = [&](unsigned n) {
    while (n--) {
      impl::measurements m;
      m.owner = &p;
      REQUIRE(m.reserve(profile_kind::compute, "once", true) == 1);
      REQUIRE(p.stats.pending_scopes == 1);
    }
  };
  push(500);
  CHECK(p.stats.pending_scopes == 0);
  CHECK(p.stats.invalid_samples == 500);
  CHECK(p.collect({}).has_more);
  std::vector<profile_sample> out(256);
  auto first = p.collect(out);
  CHECK(first.count == 256);
  CHECK(first.has_more);
  for (unsigned i = 0; i < 256; ++i)
    CHECK(out[i].scope == i + 1);
  auto last = p.collect(out);
  CHECK(last.count == 244);
  CHECK_FALSE(last.has_more);
  for (unsigned i = 0; i < 244; ++i)
    CHECK(out[i].scope == 257 + i);
  push(p.ready_limit + 1);
  CHECK(p.stats.discarded_samples == 1);
  CHECK(p.stats.ready_samples == p.ready_limit);
  CHECK(p.blocks == 0);
  p.stats.accepted_scopes = UINT64_MAX;
  push(1);
  CHECK(p.stats.saturated);
}
TEST_CASE("调试区间嵌套、提前结束以及旧代迟到", "[lifecycle][profile]") {
  static_assert(!std::is_move_constructible_v<debug_region>);
  static_assert(!std::is_copy_constructible_v<debug_region>);
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto encoder = gpu.create_command_encoder().value();
  CHECK_FALSE(encoder.debug_scope("").active());
  {
    auto outer = encoder.debug_scope("outer");
    REQUIRE(outer.active());
    REQUIRE(encoder.begin_compute_pass().ok());
    {
      auto inner = encoder.debug_scope("inner");
      CHECK(encoder.end_pass().failed());
    }
    CHECK(encoder.end_pass().ok());
    CHECK(std::move(encoder).finish().failed());
    root.poll();
    CHECK_FALSE(outer.active());
  }
  auto op = gpu.create_command_encoder().value();
  int calls{};
  GRANIT_GPU_MARKER(op, (++calls, "marker"));
  {
    GRANIT_GPU_SCOPE(op, (++calls, "scope"));
  }
  CHECK(calls == GRANIT_ENABLE_GPU_DEBUG_LABELS +
                     (GRANIT_ENABLE_GPU_DEBUG_LABELS || GRANIT_ENABLE_GPU_PROFILING));
#if GRANIT_ENABLE_GPU_PROFILING
  auto a = gpu.start_profiling().value();
  {
    auto entered = op.debug_scope("late");
    REQUIRE(gpu.stop_profiling(a));
    auto b = gpu.start_profiling().value();
    CHECK_FALSE(gpu.stop_profiling(a));
    REQUIRE(gpu.stop_profiling(b));
  }
  CHECK(gpu.profiling_statistics().pending_scopes == 1);
  CHECK(std::move(op).finish().failed());
  root.poll();
  profile_sample out;
  CHECK(gpu.collect_profiles({&out, 1}).count == 1);
  CHECK(out.capture == a);
  CHECK_FALSE(out.duration);
#else
  CHECK(gpu.start_profiling().failed());
  CHECK(std::move(op).finish().failed());
#endif
  root.request_close();
  for (unsigned i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("调试标记同步传入当前通道，不产生可提交工作", "[lifecycle][marker]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  {
    auto encoder = gpu.create_command_encoder().value();
    auto& trace = *impl::latest_commands;
    CHECK(encoder.insert_debug_marker({}).failed());
    CHECK(encoder.insert_debug_marker(std::string_view{"a\0b", 3}).failed());
    CHECK(encoder.insert_debug_marker("\xc0\x80").failed());
    CHECK(encoder.insert_debug_marker("\xed\xa0\x80").failed());
    CHECK(encoder.insert_debug_marker("\xf4\x90\x80\x80").failed());
    CHECK(encoder.insert_debug_marker("\xe2\x82").failed());
    CHECK(encoder.insert_debug_marker(std::string(256, 'x')).failed());
    CHECK(trace.markers == 0);
    REQUIRE(encoder.insert_debug_marker(std::string(255, 'x')).ok());
    CHECK(trace.marked_pass == impl::pass_kind::outside);
    CHECK(std::string_view(trace.text).size() == 255);
    REQUIRE(encoder.begin_compute_pass().ok());
    REQUIRE(encoder.insert_debug_marker(std::string_view{"\xe5\x85\x89!", 3}).ok());
    CHECK(trace.markers == 2);
    CHECK(trace.marked_pass == impl::pass_kind::compute);
    CHECK(std::string_view(trace.text) == "\xe5\x85\x89");
    REQUIRE(encoder.end_pass().ok());
    CHECK(std::move(encoder).finish().failed());
    CHECK(encoder.insert_debug_marker("late").failed());
  }
  root.request_close();
  for (unsigned i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("拒绝整条命令时不发布局部写入，保留前一次接纳的内容", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto q = gpu.default_queue();
  buffer_desc desc{128, buffer_usage::copy_src | buffer_usage::copy_dst};
  auto left = gpu.request_buffer(desc);
  auto right = gpu.request_buffer(desc);
  root.poll();
  auto a = std::move(*left.try_take()).value();
  auto b = std::move(*right.try_take()).value();
  auto begin = [&] {
    auto encoder = gpu.create_command_encoder().value();
    impl::latest_commands->safe = true;
    return encoder;
  };
  auto broken = begin();
  REQUIRE(broken.clear_buffer(a.ref(), 0, 32).ok());
  impl::latest_commands->fail_pass = true;
  CHECK(broken.begin_compute_pass().failed());
  CHECK(broken.insert_debug_marker("failed").failed());
  CHECK(std::move(broken).finish().failed());
  auto mixed = begin();
  REQUIRE(mixed.clear_buffer(a.ref(), 0, 32).ok());
  REQUIRE(mixed.copy_buffer(b.ref(), 0, a.ref(), 32, 32).ok());
  auto dependent = std::move(mixed).finish().value();
  CHECK(q.submit(dependent).issue == submit_issue::uninitialized_read);
  auto reader = begin();
  REQUIRE(reader.copy_buffer(a.ref(), 0, b.ref(), 0, 32).ok());
  auto read = std::move(reader).finish().value();
  auto write = [&](unsigned start, unsigned size, impl::submission_evidence decision) {
    auto encoder = begin();
    REQUIRE(encoder.clear_buffer(b.ref(), start, size).ok());
    impl::latest_commands->decision = decision;
    auto cmd = std::move(encoder).finish().value();
    return q.submit(cmd).status;
  };
  CHECK(write(0, 16, impl::submission_evidence::accepted) == submit_status::accepted);
  CHECK(write(12, 20, impl::submission_evidence::rejected_consumed) ==
        submit_status::rejected_consumed);
  CHECK(q.submit(dependent).issue == submit_issue::uninitialized_read);
  CHECK(q.submit(read).issue == submit_issue::uninitialized_read);
  CHECK(write(12, 20, impl::submission_evidence::accepted) == submit_status::accepted);
  CHECK(q.submit(dependent).status == submit_status::accepted);
  CHECK(q.submit(read).status == submit_status::accepted);
  root.request_close();
  for (unsigned i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
}
