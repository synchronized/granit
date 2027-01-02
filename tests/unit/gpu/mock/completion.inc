// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

TEST_CASE("乱序单项完成、前缀缺口和共享保活独立", "[lifecycle]") {
  for (bool fail : {true, false}) {
    std::size_t charged{};
    signal first, second, third;
    auto root = create_instance().value();
    auto left = open_ready(root);
    auto right = open_ready(root);
    auto a = left.default_queue(), b = right.default_queue();
    auto resource = std::make_shared<staging_page>(charged);
    std::weak_ptr<staging_page> retained = resource;
    auto x = record(first, resource), y = record(second, resource), z = record(third, resource);
    auto one = impl::timeline::submit(a, x).observer;
    auto two = impl::timeline::submit(a, y).observer;
    auto other = impl::timeline::submit(b, z).observer;
    REQUIRE((one && two && other));
    auto history = *two;
    two.reset();
    auto point = other->point();
    other.reset();
    resource.reset();
    CHECK(a.reached(point).failed());
    using ns = std::chrono::nanoseconds;
    CHECK(a.wait_for(point, ns{2}).failed());
    CHECK(a.wait_for(history.point(), ns{-1}).failed());
    CHECK(a.wait_for(history.point(), ns{0}).value() == wait_status::timeout);
    CHECK(second.budget == 0);
    CHECK(a.wait_for(history.point(), ns{27}).value() == wait_status::timeout);
    CHECK(second.budget == 27);
    CHECK(first.budget == 0);
    second.update = {caors::errc::success, true};
    third.update = {caors::errc::success, false};
    CHECK_FALSE(history.status());
    root.poll();
    REQUIRE(history.status());
    CHECK_FALSE(history.status()->failed());
    CHECK_FALSE(a.reached(history.point()).value());
    CHECK(b.reached(point).value());
    CHECK(a.wait_for(history.point(), ns{13}).value() == wait_status::timeout);
    CHECK(first.budget == 13);
    CHECK(b.wait_for(point, ns{1}).value() == wait_status::completed);
    CHECK(second.destroyed == 1);
    CHECK(third.destroyed == 0);
    first.update = {fail ? caors::errc::backend_failure : caors::errc::success, false};
    auto waited = a.wait_for(history.point(), ns{19});
    if (fail)
      CHECK(waited.failed());
    else
      CHECK(waited.value() == wait_status::completed);
    root.poll();
    REQUIRE(one->status());
    CHECK(one->status()->failed() == fail);
    if (fail)
      CHECK(a.reached(history.point()).failed());
    else
      CHECK(a.reached(history.point()).value());
    CHECK_FALSE(history.status()->failed());
    first.update = {caors::errc::success, true};
    root.request_close();
    root.poll();
    CHECK(one->status()->failed() == fail);
    CHECK_FALSE(retained.expired());
    CHECK(charged == 4096);
    CHECK(right.close_status().blocked_on() == close_blocker::execution);
    third.update.safe = true;
    root.poll();
    CHECK(retained.expired());
    CHECK(charged == 0);
    root.poll();
    CHECK(root.close_status().drained());
    CHECK(a.reached(history.point()).failed());
    CHECK_FALSE(history.status()->failed());
  }
}
TEST_CASE("先安全后交付、拒绝回滚和不明隔离", "[lifecycle]") {
  signal input;
  impl::native_task task;
  impl::timeline line;
  line.domain = 1;
  auto cmd = record(input);
  input.admission = impl::submission_evidence::rejected_reusable;
  CHECK_FALSE(line.admit(task, cmd, {}).observer);
  CHECK(cmd.has_value());
  CHECK(line.issued == 0);
  input.admission = impl::submission_evidence::accepted;
  auto observed = line.admit(task, cmd, {}).observer;
  REQUIRE(observed);
  input.update.safe = true;
  CHECK(line.poll(false));
  CHECK(input.retired == 1);
  CHECK(input.destroyed == 0);
  CHECK_FALSE(observed->status());
  input.update.outcome = caors::errc::success;
  CHECK_FALSE(line.poll(false));
  CHECK(input.retired == 1);
  CHECK(input.destroyed == 1);
  input.admission = impl::submission_evidence::indeterminate;
  input.update = {};
  cmd = record(input);
  CHECK_FALSE(line.admit(task, cmd, {}).observer);
  CHECK_FALSE(cmd);
  CHECK(line.issued == 1);
  CHECK(line.poll(false));
  cmd = record(input);
  CHECK_FALSE(line.admit(task, cmd, {}).observer);
  CHECK(input.calls == 3);
  input.update.safe = true;
  CHECK_FALSE(line.poll(false));
  CHECK(input.retired == 2);
}
TEST_CASE("耗尽前拒绝且不消费命令", "[lifecycle]") {
  signal input;
  impl::native_task task;
  impl::timeline line;
  line.domain = 1;
  line.prefix = line.issued = UINT64_MAX - line.entries.size() - 1;
  for (std::size_t i = 0; i < line.entries.size(); ++i) {
    auto cmd = record(input);
    REQUIRE(line.admit(task, cmd, {}).observer);
  }
  auto extra = record(input);
  CHECK_FALSE(line.admit(task, extra, {}).observer);
  input.update = {caors::errc::success, true};
  CHECK_FALSE(line.poll(false));
  REQUIRE(line.admit(task, extra, {}).observer);
  CHECK_FALSE(line.poll(false));
  extra = record(input);
  CHECK(line.prefix == UINT64_MAX);
  CHECK_FALSE(line.admit(task, extra, {}).observer);
  CHECK(extra.has_value());
  CHECK(input.calls == 33);
}

TEST_CASE("报告空间不足不影响首错、迟到丢失和关闭排空", "[fault][diagnostics]") {
  for (bool close_first : {false, true}) {
    CAPTURE(close_first);
    signal failed;
    auto root = create_instance().value();
    auto owner = open_ready(root);
    char storage[128]{'!'};
    CHECK(owner.close_status().format_fault(storage).empty());
    CHECK(storage[0] == '!');
    auto command = record(failed);
    auto queue = owner.default_queue();
    auto observed = impl::timeline::submit(queue, command).observer;
    REQUIRE(observed);
    if (close_first)
      root.request_close();
    failed.update = {caors::errc::backend_failure, false, false, false};
    root.poll();
    const auto initial = owner.close_status();
    REQUIRE(initial.first_fault() == close_fault::completion_failed);
    REQUIRE(initial.error().failed());
    REQUIRE_FALSE(initial.device_lost());
    REQUIRE(observed->status());
    CHECK(observed->status()->failed());
    CHECK(initial.format_fault({}).empty());
    auto text = initial.format_fault(storage);
    REQUIRE(text.starts_with("first=completion_failed code="));
    REQUIRE(text.ends_with("device_lost=false blocked_on=safety drained=false"));
    char limited[128]{};
    const auto size = text.size();
    CHECK(initial.format_fault({limited, size - 1}).empty());
    CHECK(std::ranges::all_of(limited, [](char c) { return c == 0; }));
    CHECK(initial.format_fault({limited, size}) == text);
    root.request_close();
    failed.update.lost = true;
    root.poll();
    const auto loss = owner.close_status();
    CHECK(loss.first_fault() == close_fault::completion_failed);
    CHECK(loss.device_lost());
    CHECK(loss.blocked_on() == close_blocker::safety);
    CHECK(failed.retired == 0);
    CHECK(loss.format_fault({limited, 1}).empty());
    CHECK(root.close_status().device_lost());
    failed.update.safe = true;
    root.poll();
    CHECK(failed.retired == 1);
    CHECK(failed.destroyed == 0);
    CHECK(owner.close_status().blocked_on() == close_blocker::callback);
    CHECK_FALSE(root.close_status().drained());
    failed.update.quiet = true;
    for (int i = 0; i < 4; ++i)
      root.poll();
    CHECK(failed.destroyed == 1);
    CHECK(failed.retired == 1);
    CHECK(observed->status()->failed());
    const auto final = root.close_status();
    CHECK(final.drained());
    CHECK(final.first_fault() == close_fault::completion_failed);
    CHECK(final.error().code() == initial.error().code());
    CHECK(final.format_fault(limited).ends_with("device_lost=true blocked_on=none drained=true"));
    CHECK(initial.format_fault(limited) == text);
  }
}

TEST_CASE("接纳不明只关闭本设备，迟到丢失不能替代使用结束证据", "[lifecycle]") {
  signal known, unknown;
  auto root = create_instance().value();
  auto owner = open_ready(root);
  auto frames = owner.create_frame_context({1}).value();
  auto held = frames.try_begin().value();
  auto peer = open_ready(root);
  auto target = owner.default_queue();
  auto first = record(known);
  auto accepted = impl::timeline::submit(target, first).observer;
  REQUIRE(accepted);
  unknown.admission = impl::submission_evidence::indeterminate;
  auto cmd = record(unknown);
  auto uncertain = impl::timeline::submit(target, cmd);
  CHECK_FALSE(uncertain.observer);
  CHECK_FALSE(cmd);
  CHECK(owner.close_status().first_fault() == close_fault::admission_unknown);
  CHECK_FALSE(owner.close_status().device_lost());
  char report[128];
  CHECK(owner.close_status().format_fault({report, 1}).empty());
  CHECK(root.close_status().error().failed());
  CHECK(owner.close_status().blocked_on() == close_blocker::safety);
  auto retry = record(unknown);
  CHECK_FALSE(impl::timeline::submit(target, retry).observer);
  CHECK(retry.has_value());
  CHECK(unknown.calls == 1);
  known.update = {caors::errc::success, true};
  root.poll();
  REQUIRE(accepted->status());
  CHECK(accepted->status()->ok());
  unknown.update.lost = true;
  root.poll();
  CHECK(owner.close_status().device_lost());
  CHECK(frames.try_begin().error().issue == frame_issue::device_lost);
  held.end();
  CHECK(root.close_status().device_lost());
  CHECK(owner.close_status().first_fault() == close_fault::admission_unknown);
  CHECK(accepted->status()->ok());
  CHECK(unknown.retired == 0);
  CHECK(peer.default_queue().check(peer, queue_operation::graphics).ok());
  unknown.update.safe = true;
  unknown.update.quiet = false;
  root.poll();
  CHECK(unknown.retired == 1);
  CHECK(unknown.destroyed == 0);
  auto text = owner.close_status().format_fault(report);
  CHECK(text.starts_with("first=admission_unknown "));
  CHECK(text.ends_with("device_lost=true blocked_on=callback drained=false"));
  CHECK(owner.close_status().blocked_on() == close_blocker::callback);
  CHECK_FALSE(owner.close_status().drained());
  unknown.update.quiet = true;
  root.poll();
  root.poll();
  CHECK(owner.close_status().drained());
  CHECK(unknown.destroyed == 1);
  CHECK_FALSE(root.close_status().drained());
  root.request_close();
  root.poll();
  CHECK(root.close_status().drained());
  CHECK(root.close_status().first_fault() == close_fault::admission_unknown);
}
TEST_CASE("同轮丢失优先于尚未交付的成功，关闭后仍推进安全清理", "[lifecycle]") {
  for (bool during_submit : {false, true}) {
    signal ready, loss;
    auto root = create_instance().value();
    auto owner = open_ready(root);
    auto target = owner.default_queue();
    auto a = record(ready), b = record(loss);
    auto observed = impl::timeline::submit(target, a).observer;
    REQUIRE(observed);
    if (during_submit)
      loss.admission = impl::submission_evidence::device_lost;
    auto late = impl::timeline::submit(target, b).observer;
    CHECK(late.has_value() != during_submit);
    ready.update = {caors::errc::success, true};
    loss.update = {caors::errc::backend_failure, false, true};
    root.request_close();
    root.request_close();
    root.poll();
    REQUIRE(observed->status());
    CHECK(observed->status()->failed());
    CHECK(target.reached(observed->point()).failed());
    CHECK(owner.close_status().first_fault() == close_fault::device_lost);
    CHECK(root.close_status().blocked_on() == close_blocker::safety);
    CHECK(root.close_status().device_lost());
    CHECK_FALSE(root.close_status().drained());
    CHECK(loss.retired == 0);
    loss.update = {caors::errc::success, true};
    root.poll();
    root.poll();
    CHECK(root.close_status().drained());
    CHECK(root.close_status().error().failed());
    CHECK(root.close_status().blocked_on() == close_blocker::none);
    CHECK(observed->status()->failed());
    CHECK(loss.retired == 1);
  }
}

struct restore_route {
  std::shared_ptr<caors::log_route> previous = caors::default_log_route();
  ~restore_route() { caors::set_default_log_route(previous); }
};

TEST_CASE("生产提交的诊断路由不影响拒绝重试、失败交付和延迟退休", "[diagnostics]") {
  restore_route restore;
  struct capture final : caors::log_sink {
    std::vector<impl::operation_id> ids;
    void write(const caors::log_record& entry) override {
      CHECK(entry.channel == "granit.gpu");
      CHECK(entry.category == entry.channel);
      CHECK(entry.level == caors::log_level::error);
      CHECK(entry.source == (ids.empty() ? "submission_rejected" : "delivery_failed"));
      ids.push_back({entry.context.trace, entry.context.span});
    }
  };
  enum class mode { normal, disabled, closed, full, expired };
  for (auto state : {mode::normal, mode::disabled, mode::closed, mode::full, mode::expired}) {
    CAPTURE(static_cast<int>(state));
    auto buffer = std::make_shared<caors::log_buffer>(state == mode::full ? 1 : 4, 1024);
    auto route = std::make_shared<caors::log_route>(buffer);
    caors::set_default_log_route(state == mode::disabled ? nullptr : route);
    if (state == mode::closed)
      REQUIRE(route->close());
    signal input;
    auto root = create_instance().value();
    auto owner = open_ready(root);
    auto target = owner.default_queue();
    auto command = record(input);
    input.admission = impl::submission_evidence::rejected_reusable;
    REQUIRE(impl::timeline::submit(target, command).issue == submit_issue::backend_failure);
    REQUIRE(command);
    input.admission = impl::submission_evidence::accepted;
    auto accepted = impl::timeline::submit(target, command).observer;
    REQUIRE(accepted);
    if (state == mode::expired)
      route.reset();
    root.request_close();
    input.update = {caors::errc::backend_failure, false, false, false};
    root.poll();
    REQUIRE(accepted->status());
    CHECK(accepted->status()->failed());
    CHECK(input.retired == 0);
    CHECK(owner.close_status().blocked_on() == close_blocker::safety);
    input.update.safe = true;
    root.poll();
    CHECK(input.retired == 1);
    CHECK(input.destroyed == 0);
    input.update.quiet = true;
    for (int i = 0; i < 5 && !root.close_status().drained(); ++i)
      root.poll();
    CHECK(root.close_status().drained());
    CHECK(root.close_status().first_fault() == close_fault::completion_failed);
    CHECK(input.retired == 1);
    CHECK(input.destroyed == 1);
    capture sink;
    const auto count = buffer->drain(sink);
    CHECK(buffer->dropped(caors::log_drop::full) == (state == mode::full ? 1 : 0));
    if (state == mode::normal) {
      REQUIRE(count == 2);
      REQUIRE(sink.ids.size() == 2);
      CHECK(sink.ids[0].device != 0);
      CHECK(sink.ids[0].device == sink.ids[1].device);
      CHECK(sink.ids[0].operation != 0);
      CHECK(sink.ids[0].operation < sink.ids[1].operation);
    } else {
      CHECK(count == (state == mode::full || state == mode::expired ? 1 : 0));
    }
  }
}

TEST_CASE("接纳不明的操作号按设备代区分，反复推进只报告一次", "[diagnostics]") {
  restore_route restore;
  struct capture final : caors::log_sink {
    std::vector<impl::operation_id> ids;
    void write(const caors::log_record& entry) override {
      if (entry.source == "admission_unknown")
        ids.push_back({entry.context.trace, entry.context.span});
    }
  };
  auto sink = std::make_shared<capture>();
  auto route = std::make_shared<caors::log_route>(sink);
  caors::set_default_log_route(route);
  for (int i = 0; i < 2; ++i) {
    signal input;
    auto root = create_instance().value();
    auto owner = open_ready(root);
    input.admission = impl::submission_evidence::indeterminate;
    auto command = record(input);
    auto result = impl::timeline::submit(owner.default_queue(), command);
    REQUIRE(result.issue == submit_issue::admission_unknown);
    root.request_close();
    root.poll();
    CHECK(input.retired == 0);
    input.update.safe = true;
    for (int j = 0; j < 5 && !root.close_status().drained(); ++j)
      root.poll();
    REQUIRE(root.close_status().drained());
    CHECK(input.retired == 1);
  }
  REQUIRE(sink->ids.size() == 2);
  CHECK(sink->ids[0].device != sink->ids[1].device);
  CHECK(sink->ids[0].operation == sink->ids[1].operation);
}

TEST_CASE("限时等待传播同轮设备丢失", "[lifecycle]") {
  auto root = create_instance().value();
  auto owner = open_ready(root);
  auto q = owner.default_queue();
  signal a, b;
  auto first = record(a, {}), second = record(b, {});
  auto x = impl::timeline::submit(q, first).observer;
  auto y = impl::timeline::submit(q, second).observer;
  REQUIRE((x && y));
  a.update = {caors::errc::success, true};
  b.update = {caors::errc::backend_failure, true, true};
  CHECK(q.wait_for(x->point(), std::chrono::nanoseconds{1}).value() == wait_status::device_lost);
  CHECK(x->status()->failed());
  CHECK(owner.close_status().device_lost());
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
