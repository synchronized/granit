// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

static_assert(!std::is_copy_constructible_v<frame_context>);
static_assert(!std::is_copy_constructible_v<frame_lease>);

TEST_CASE("两个视图共用一帧，直到最后一份执行安全结束才复用", "[presentation]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  CHECK(d.create_frame_context({0}).failed());
  auto frames = d.create_frame_context({1}).value();
  auto other = d.create_frame_context({1}).value();
  auto pending = d.request_buffer({16, buffer_usage::copy_dst});
  root.poll();
  auto target = std::move(*pending.try_take()).value();
  auto frame = frames.try_begin().value();
  auto left = frame.create_command_encoder().value();
  auto* slow = impl::latest_commands;
  auto right = frame.create_command_encoder().value();
  auto* fast = impl::latest_commands;
  // 保留独立的 CPU 录制借用，不能由两个视图的执行完成代为归还。
  auto cpu = std::make_unique<command_encoder>(frame.create_command_encoder().value());
  const auto* slot = impl::latest_commands->frame.get();
  REQUIRE(slot);
  const auto incarnation = slot->incarnation;
  frame.end();
  frame.end();
  CHECK(frame.create_command_encoder().failed());
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  CHECK(other.try_begin().ok());
  auto record = [&](command_encoder& encoder) {
    REQUIRE(encoder.clear_buffer(target.ref(), 0, 16).ok());
    return std::move(encoder).finish().value();
  };
  auto first = record(left);
  auto second = record(right);
  root.poll();
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  auto q = d.default_queue();
  REQUIRE(q.submit(first).status == submit_status::accepted);
  root.poll();
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  auto result = q.submit(second);
  REQUIRE(result.observer);
  fast->safe = true;
  root.poll();
  CHECK(result.observer->status().has_value());
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  slow->mapping = true;
  root.poll();
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  slow->mapping = false;
  SECTION("先还 CPU 借用，慢提交仍阻止复用") {
    cpu.reset();
    root.poll();
    CHECK(frames.try_begin().error().issue == frame_issue::busy);
    slow->safe = true;
  }
  SECTION("先完成慢提交，CPU 借用仍阻止复用") {
    slow->safe = true;
    root.poll();
    CHECK(frames.try_begin().error().issue == frame_issue::busy);
    REQUIRE(cpu);
    CHECK(cpu->clear_buffer(target.ref(), 0, 16).ok());
    cpu.reset();
  }
  root.poll();
  auto next = frames.try_begin().value();
  {
    auto probe = next.create_command_encoder();
    REQUIRE(probe.ok());
    REQUIRE(impl::latest_commands->frame.get() == slot);
    CHECK(slot->incarnation != incarnation);
  }
  root.poll();
  frame.end();
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  auto moved = std::move(next);
  CHECK(next.create_command_encoder().failed());
  frames.request_close();
  CHECK(moved.create_command_encoder().failed());
  CHECK(frames.try_begin().error().issue == frame_issue::closed);
  root.poll();
  CHECK(frames.close_status().blocked_on() == close_blocker::frame_lease);
  moved.end();
  root.poll();
  CHECK(frames.close_status().drained());
  CHECK(other.try_begin().ok());
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("帧槽和提交容量独立，拒绝重试或放弃未提交命令都保持正确借用", "[presentation]") {
  auto root = create_instance().value();
  CHECK(root.request_device({.submission_capacity = 0}).try_take()->failed());
  CHECK(root.request_adapter({.submission_capacity = 33}).try_take()->failed());
  auto opening = root.request_device({.submission_capacity = 1});
  latest->ready = latest->quiet = true;
  root.poll();
  auto d = std::move(*opening.try_take()).value();
  auto pending = d.request_buffer({16, buffer_usage::copy_dst});
  root.poll();
  auto target = std::move(*pending.try_take()).value();
  auto frames = d.create_frame_context({2}).value();
  auto record = [&] {
    auto lease = frames.try_begin().value();
    auto encoder = lease.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(target.ref(), 0, 16).ok());
    return std::move(encoder).finish().value();
  };
  auto a = record();
  impl::latest_commands->safe = true;
  auto b = record();
  auto* work = impl::latest_commands;
  auto q = d.default_queue();
  REQUIRE(q.submit(a).status == submit_status::accepted);
  CHECK(q.submit(b).issue == submit_issue::capacity);
  CHECK_FALSE(b.empty());
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  root.poll();
  auto held = record();
  frames.request_close();
  work->decision = impl::submission_evidence::rejected_reusable;
  CHECK(q.submit(b).status == submit_status::rejected_reusable);
  work->decision = impl::submission_evidence::accepted;
  CHECK(q.submit(b).status == submit_status::accepted);
  held.reset();
  root.poll();
  CHECK_FALSE(frames.close_status().drained());
  work->safe = true;
  for (int i = 0; i < 3; ++i)
    root.poll();
  CHECK(frames.close_status().drained());
  auto live_frames = d.create_frame_context({1}).value();
  auto lease = live_frames.try_begin().value();
  d.request_close();
  root.poll();
  CHECK_FALSE(d.close_status().drained());
  CHECK(lease.create_command_encoder().failed());
  lease.end();
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("交换链重配失败不恢复旧配置，取消和关闭解除窗口占用", "[presentation]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto window = root.create_surface(surface_source::canvas("#stage")).value();
  auto desc = d.query_surface(window.ref()).value().recommend({64, 32}).value();
  auto cancelled = d.request_swapchain(window.ref(), desc);
  root.poll();
  cancelled.cancel();
  CHECK(cancelled.try_take()->failed());
  root.poll();
  auto request = d.request_swapchain(window.ref(), desc);
  root.poll();
  auto owner = std::move(*request.try_take()).value();
  CHECK(owner.configuration().value().pixels.width == 64);
  auto bad = desc;
  bad.mode = present_mode::mailbox;
  REQUIRE(owner.request_reconfigure(bad).ok());
  CHECK(owner.configuration().failed());
  root.poll();
  CHECK(owner.state() == target_state::failed);
  CHECK(owner.configuration().error().code() == caors::make_error_code(caors::errc::unsupported));
  REQUIRE(owner.request_reconfigure(desc).ok());
  root.poll();
  CHECK(owner.configuration().ok());
  d.request_close();
  CHECK(owner.configuration().failed());
  root.poll();
  CHECK(owner.close_status().drained());
  CHECK_FALSE(window.close_status().drained());
  root.request_close();
  for (unsigned i = 0; i < 5; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("双窗口共用帧槽，快速窗口呈现后仍需等待慢提交", "[presentation]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto a = root.create_surface(surface_source::canvas("#left")).value();
  auto b = root.create_surface(surface_source::canvas("#right")).value();
  auto desc = d.query_surface(a.ref()).value().recommend({64, 32}).value();
  auto left = d.request_swapchain(a.ref(), desc);
  auto right = d.request_swapchain(b.ref(), desc);
  root.poll();
  auto first = std::move(*left.try_take()).value();
  auto second = std::move(*right.try_take()).value();
  auto frames = d.create_frame_context({1}).value();
  auto lease = frames.try_begin().value();
  auto submit_view = [&](swapchain& chain, bool ready) {
    auto image = chain.try_acquire().value();
    auto encoder = lease.create_command_encoder().value();
    CHECK(encoder.begin_render_pass(image.view(), attachment_load::load).failed());
    REQUIRE(encoder.begin_render_pass(image.view()).ok());
    REQUIRE(encoder.end_pass().ok());
    CHECK(encoder.begin_render_pass(image.view()).failed());
    REQUIRE(encoder.begin_render_pass(image.view(), attachment_load::load).ok());
    REQUIRE(encoder.end_pass().ok());
    auto* commands = impl::latest_commands;
    commands->safe = ready;
    auto cmd = std::move(encoder).finish().value();
    auto result = d.default_queue().submit(cmd);
    REQUIRE(result.observer);
    REQUIRE(chain.present(image, result.observer->point()).disposition ==
            present_disposition::queued);
    return commands;
  };
  auto* slow = submit_view(first, false);
  submit_view(second, true);
  lease.end();
  root.poll();
  CHECK(frames.try_begin().error().issue == frame_issue::busy);
  slow->safe = true;
  root.poll();
  CHECK(frames.try_begin().ok());
  root.request_close();
  for (unsigned i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("左窗延迟退休时右窗仅重试未完成的操作", "[presentation]") {
  for (bool submitted : {false, true}) {
    surface_kind kinds[] = {surface_kind::canvas};
    auto root = create_instance({kinds}).value();
    auto d = open_ready(root);
    auto a = root.create_surface(surface_source::canvas("#left")).value();
    auto b = root.create_surface(surface_source::canvas("#right")).value();
    auto desc = d.query_surface(a.ref()).value().recommend({64, 32}).value();
    auto left = d.request_swapchain(a.ref(), desc);
    auto right = d.request_swapchain(b.ref(), desc);
    root.poll();
    auto first = std::move(*left.try_take()).value();
    auto second = std::move(*right.try_take()).value();
    auto image = second.try_acquire().value();
    auto encoder = d.create_command_encoder().value();
    REQUIRE(encoder.begin_render_pass(image.view()).ok());
    REQUIRE(encoder.end_pass().ok());
    impl::latest_commands->safe = true;
    auto cmd = std::move(encoder).finish().value();
    auto queue = d.default_queue();
    std::optional<completion_point> point;
    auto submit = [&] {
      auto result = queue.submit(cmd);
      REQUIRE(result.observer);
      point = result.observer->point();
    };
    if (submitted)
      submit();
    latest->delay = 4;
    a.request_close();
    for (unsigned event = 1; event <= 3; ++event) {
      root.poll();
      REQUIRE(latest->retire_calls == event);
      CHECK_FALSE(first.close_status().drained());
      if (submitted) {
        auto retry = second.present(image, *point);
        CHECK(retry.disposition == present_disposition::retained);
        CHECK(image.configuration().ok());
        CHECK(retry.error.code() == caors::make_error_code(caors::errc::pending));
      } else {
        auto retry = queue.submit(cmd);
        CHECK(retry.status == submit_status::rejected_reusable);
        CHECK(retry.issue == submit_issue::capacity);
        CHECK_FALSE(cmd.empty());
      }
      CHECK_FALSE(image.empty());
      CHECK(latest->submits == (submitted ? 1u : 0u));
      CHECK(latest->presents == 0);
    }
    root.poll();
    REQUIRE(first.close_status().drained());
    if (!submitted)
      submit();
    CHECK(second.present(image, *point).disposition == present_disposition::queued);
    CHECK(latest->submits == 1);
    CHECK(latest->presents == 1);
    root.request_close();
    for (unsigned i = 0; i < 8; ++i)
      root.poll();
    CHECK(root.close_status().drained());
  }
}

TEST_CASE("退休中发现设备丢失应立即传播，其他使用仍须等到安全", "[presentation]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto target = root.create_surface(surface_source::canvas("#retire")).value();
  auto desc = d.query_surface(target.ref()).value().recommend({64, 32}).value();
  auto opening = d.request_swapchain(target.ref(), desc);
  root.poll();
  auto chain = std::move(*opening.try_take()).value();
  latest->delay = 3;
  latest->lose_on_retire = true;
  chain.request_close();
  root.poll();
  CHECK(d.close_status().device_lost());
  CHECK(root.close_status().device_lost());
  CHECK_FALSE(chain.close_status().drained());
  CHECK_FALSE(d.close_status().drained());
  root.request_close();
  for (unsigned i = 0; i < 8; ++i)
    root.poll();
  CHECK(chain.close_status().drained());
  CHECK(root.close_status().drained());
  CHECK(root.close_status().first_fault() == close_fault::device_lost);
}
TEST_CASE("交换链交叠保活有上限，重配和关闭等待全部旧视图", "[presentation]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto window = root.create_surface(surface_source::canvas("#overlap")).value();
  auto desc = d.query_surface(window.ref()).value().recommend({64, 32}).value();
  latest->overlap_presented_views = true;
  auto opening = d.request_swapchain(window.ref(), desc);
  root.poll();
  auto chain = std::move(*opening.try_take()).value();
  auto submit = [&] {
    CHECK(chain.try_acquire({0}).error().issue == acquire_issue::failed);
    CHECK(chain.try_acquire({3}).error().issue == acquire_issue::failed);
    auto next = chain.try_acquire({.max_presented_frames = 2});
    REQUIRE(next.ok());
    auto image = std::move(next).value();
    REQUIRE(chain.try_acquire({.max_presented_frames = 2}).error().issue ==
            acquire_issue::not_ready);
    auto record = [&] {
      auto encoder = d.create_command_encoder().value();
      REQUIRE(encoder.begin_render_pass(image.view()).ok());
      REQUIRE(encoder.end_pass().ok());
      impl::latest_commands->safe = true;
      return std::move(encoder).finish().value();
    };
    auto keep = record();
    auto cmd = record();
    auto receipt = d.default_queue().submit(cmd);
    REQUIRE(receipt.observer);
    REQUIRE(chain.present(image, receipt.observer->point()).disposition ==
            present_disposition::queued);
    return keep;
  };
  auto first = submit();
  CHECK(chain.try_acquire().error().issue == acquire_issue::not_ready);
  auto second = submit();
  root.poll();
  CHECK(chain.try_acquire({.max_presented_frames = 2}).error().issue == acquire_issue::not_ready);
  CHECK(d.default_queue().submit(second).issue == submit_issue::expired_image);
  CHECK(second.empty());
  root.poll();
  auto third = submit();
  REQUIRE(chain.request_reconfigure(desc).ok());
  third.reset();
  root.poll();
  CHECK(chain.state() == target_state::reconfiguring);
  first.reset();
  for (unsigned i = 0; i < 8 && chain.state() == target_state::reconfiguring; ++i)
    root.poll();
  REQUIRE(chain.state() == target_state::ready);
  auto fourth = submit();
  auto fifth = submit();
  chain.request_close();
  fourth.reset();
  for (unsigned i = 0; i < 4; ++i)
    root.poll();
  CHECK_FALSE(chain.close_status().drained());
  fifth.reset();
  root.request_close();
  for (unsigned i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("取得资格绑定目标和一次提交，未释放录制阻止退休", "[presentation]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto a = root.create_surface(surface_source::canvas("#left")).value();
  auto b = root.create_surface(surface_source::canvas("#right")).value();
  auto desc = d.query_surface(a.ref()).value().recommend({64, 32}).value();
  auto left = d.request_swapchain(a.ref(), desc);
  auto right = d.request_swapchain(b.ref(), desc);
  root.poll();
  auto first = std::move(*left.try_take()).value();
  auto second = std::move(*right.try_take()).value();
  auto img = first.try_acquire().value();
  REQUIRE(img.configuration().ok());
  CHECK(img.configuration().value().pixels.width == 64);
  CHECK(img.configuration().value().pixels.height == 32);
  auto record = [&] {
    auto encoder = d.create_command_encoder().value();
    REQUIRE(encoder.begin_render_pass(img.view()).ok());
    REQUIRE(encoder.end_pass().ok());
    granit::gpu::detail::latest_commands->safe = true;
    return std::move(encoder).finish().value();
  };
  auto cmd = record();
  auto duplicate = record();
  latest->busy = true;
  auto deferred = d.default_queue().submit(cmd);
  CHECK(deferred.issue == submit_issue::capacity);
  CHECK_FALSE(deferred.accepted());
  CHECK(deferred.retry_after_poll());
  char report[256];
  CHECK(deferred.format_fault(report).starts_with("status=rejected_reusable issue=capacity "));
  CHECK(deferred.status == submit_status::rejected_reusable);
  CHECK_FALSE(cmd.empty());
  CHECK(second.try_acquire().error().issue == acquire_issue::not_ready);
  latest->busy = false;
  auto receipt = d.default_queue().submit(cmd);
  REQUIRE(receipt.observer);
  auto point = receipt.observer->point();
  CHECK(receipt.accepted());
  CHECK_FALSE(receipt.retry_after_poll());
  CHECK(receipt.format_fault(report).empty());
  CHECK(second.present(img, point).disposition == present_disposition::retained);
  CHECK_FALSE(img.empty());
  latest->busy = true;
  auto retry = first.present(img, point);
  CHECK(retry.disposition == present_disposition::retained);
  CHECK(img.configuration().ok());
  CHECK(retry.error.code() == caors::make_error_code(caors::errc::pending));
  latest->busy = false;
  CHECK(first.present(img, point).disposition == present_disposition::queued);
  CHECK(img.configuration().failed());
  CHECK(first.try_acquire({.max_presented_frames = 2}).error().issue == acquire_issue::not_ready);
  CHECK(d.default_queue().submit(duplicate).issue == submit_issue::expired_image);
  root.poll();
  img = second.try_acquire().value();
  auto old = record();
  b.request_close();
  root.poll();
  CHECK_FALSE(b.close_status().drained());
  CHECK(d.default_queue().submit(old).issue == submit_issue::expired_image);
  root.request_close();
  for (unsigned i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
