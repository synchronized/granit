// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

namespace {
TEST_CASE("回读副本独立放弃，提交观察者不延长数据寿命", "[readback]") {
  for (bool abandon : {false, true}) {
    CAPTURE(abandon);
    auto root = create_instance().value();
    auto gpu = open_ready(root);
    auto request = gpu.request_buffer({16, buffer_usage::copy_src | buffer_usage::copy_dst});
    root.poll();
    auto buffer = std::move(*request.try_take()).value();
    auto encoder = gpu.create_command_encoder().value();
    auto* work = impl::latest_commands;
    work->mapping = true;
    REQUIRE(encoder.clear_buffer(buffer.ref(), 0, 16).ok());
    REQUIRE(encoder.read_buffer(buffer.ref(), 0, 16).ok());
    std::weak_ptr<impl::download_state> pending = work->output;
    auto command = std::move(encoder).finish().value();
    auto receipt = gpu.default_queue().submit(command);
    REQUIRE(receipt.download);
    auto other = receipt.download;
    *other = *receipt.download;
    receipt.download.reset();
    root.poll();
    REQUIRE(receipt.observer->status()->ok());
    CHECK_FALSE(other->status());
    if (abandon)
      other.reset();
    root.request_close();
    root.poll();
    REQUIRE_FALSE(root.close_status().drained());
    REQUIRE_FALSE(pending.expired());
    std::uint32_t words[]{1, 2, 3, 4};
    work->output->copy(words);
    CHECK(work->output->data.bytes.view().empty() == abandon);
    work->mapping = false;
    work->safe = true;
    for (unsigned i = 0; i < 6; ++i)
      root.poll();
    REQUIRE(root.close_status().drained());
    if (other) {
      REQUIRE(other->status()->ok());
      auto data = other->status()->value();
      other.reset();
      CHECK(data.bytes.view().size() == sizeof(words));
    }
    CHECK(pending.expired());
    CHECK(receipt.observer->status()->ok());
  }
}

TEST_CASE("回读等待连续成功、映射及回调结束，失败时禁止发布数据", "[readback]") {
  for (unsigned scenario = 0; scenario < 4; ++scenario) {
    CAPTURE(scenario);
    auto root = create_instance().value();
    auto gpu = open_ready(root);
    auto q = gpu.default_queue();
    auto request = gpu.request_buffer({16, buffer_usage::copy_src | buffer_usage::copy_dst});
    root.poll();
    auto buffer = std::move(*request.try_take()).value();
    auto write = gpu.create_command_encoder().value();
    auto* producer = impl::latest_commands;
    REQUIRE(write.clear_buffer(buffer.ref(), 0, 16).ok());
    auto before = std::move(write).finish().value();
    REQUIRE(q.submit(before).status == submit_status::accepted);
    auto read = gpu.create_command_encoder().value();
    auto* copy = impl::latest_commands;
    copy->mapping = true;
    REQUIRE(read.read_buffer(buffer.ref(), 0, 16).ok());
    auto command = std::move(read).finish().value();
    auto receipt = q.submit(command);
    REQUIRE(receipt.download);
    caors::async_runtime runtime;
    caors::manual_executor render{2, 2};
    auto wait_read = [](readback data) -> caors::task<await_result<readback_data>> {
      co_return co_await std::move(data);
    };
    auto task = runtime.root_scope()
                    .spawn(wait_read(*receipt.download), caors::executor_ref{render})
                    .value();
    REQUIRE(render.poll() == 1);
    root.poll();
    REQUIRE(receipt.observer->status()->ok());
    CHECK(render.poll() == 0);
    CHECK_FALSE(receipt.download->status());
    if (scenario == 3) {
      copy->lost = true;
      root.poll();
      CHECK(receipt.download->status()->failed());
    }
    std::uint32_t words[]{1, 2, 3, 4};
    if (scenario != 2)
      copy->output->copy(words);
    copy->mapping = false;
    copy->safe = true;
    root.poll();
    if (scenario != 3)
      CHECK_FALSE(receipt.download->status());
    producer->safe = true;
    producer->invalid = scenario == 1;
    root.request_close();
    for (unsigned i = 0; i < 6; ++i)
      root.poll();
    REQUIRE(root.close_status().drained());
    auto result = receipt.download->status();
    REQUIRE(result);
    CHECK(result->ok() == (scenario == 0));
    REQUIRE(render.poll() == 1);
    auto awaited = std::move(task).try_get().value();
    REQUIRE(awaited.ok() == result->ok());
    if (awaited.failed())
      CHECK(std::get<caors::error>(awaited.error()).code() == result->error().code());
    CHECK(runtime.drained());
    render.close();
    if (result->ok())
      CHECK(result->value().bytes.view().size() == 16);
  }
}
}
