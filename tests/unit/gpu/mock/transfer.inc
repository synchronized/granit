// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

TEST_CASE("块布局按逻辑区域检查边缘和末行，预算逐级取整", "[transfer]") {
  using f = texture_format;
  texture_desc desc{12, 12, 6, 4, f::bc7_rgba_unorm_srgb, texture_usage::copy_dst, true};
  auto info = describe_texture_format(desc.format);
  REQUIRE(info);
  CHECK(info->compressed);
  CHECK(info->srgb);
  CHECK(texture_format_size(desc.format) == 0);
  CHECK(impl::texture_bytes(desc) == (9 + 4 + 1 + 1) * 16 * 6);
  auto layout = compute_texture_layout(desc, {1, 5, 0, 0, 6, 6}, {8, 48});
  REQUIRE(layout);
  CHECK(layout->row_bytes == 32);
  CHECK(layout->rows == 2);
  CHECK(layout->row_pitch == 48);
  CHECK(layout->required_bytes == 88);
  CHECK(compute_texture_layout(desc, {1, 0, 4, 4, 2, 2})->required_bytes == 16);
  CHECK(compute_texture_layout(desc, {3, 0, 0, 0, 1, 1})->required_bytes == 16);
  for (texture_region region : {texture_region{1, 0, 2, 0, 4, 4},
                                {1, 0, 0, 0, 2, 4},
                                {1, 0, 0, 1, 4, 4},
                                {1, 0, 0, 0, 4, 3},
                                {1, 6, 0, 0, 4, 4},
                                {4, 0, 0, 0, 1, 1}})
    CHECK_FALSE(compute_texture_layout(desc, region));
  for (data_layout source : {data_layout{0, 31}, {UINT64_MAX, 0}, {1, UINT64_MAX}})
    CHECK_FALSE(compute_texture_layout(desc, {1, 0, 0, 0, 6, 6}, source));
  desc.format = f::astc_6x5_unorm;
  CHECK(compute_texture_layout(desc, {0, 0, 0, 0, 12, 12})->required_bytes == 96);
  desc.format = f::r8_unorm;
  CHECK(compute_texture_layout(desc, {1, 0, 0, 0, 6, 6})->required_bytes == 36);
  desc.format = f::rg8_unorm;
  CHECK(compute_texture_layout(desc, {1, 0, 0, 0, 6, 6})->required_bytes == 72);
  desc.format = f::depth32_float;
  CHECK_FALSE(compute_texture_layout(desc, {1, 0, 0, 0, 6, 6}));
  CHECK_FALSE(describe_texture_format(f::none));
  CHECK_FALSE(describe_texture_format(static_cast<f>(255)));
  desc = {UINT32_MAX, UINT32_MAX, 1, 1, f::rgba16_float};
  CHECK_FALSE(compute_texture_layout(desc, {0, 0, 0, 0, UINT32_MAX, UINT32_MAX}));
  CHECK(impl::texture_bytes(desc) == 0);
}

TEST_CASE("底层预算跟随分配寿命，多个提交共享同一资源只计一次", "[transfer]") {
  auto root = create_instance().value();
  device_desc options{};
  options.budget.resources = 64;
  options.budget.readback = 0;
  auto opening = root.request_device(options);
  latest->ready = latest->quiet = true;
  root.poll();
  auto d = std::move(*opening.try_take()).value();
  auto peer = open_ready(root);
  CHECK(d.effective_budget().value().readback == 0);
  buffer_desc desc{64, buffer_usage::copy_dst, memory_intent::upload};
  auto strict = desc;
  strict.require_mapping = true;
  CHECK(d.request_buffer(strict).try_take()->error().reason.code() ==
        caors::make_error_code(caors::errc::unsupported));
  auto first = d.request_buffer(desc);
  auto denied = d.request_buffer(desc);
  root.poll();
  auto target = std::move(*first.try_take()).value();
  auto failure = denied.try_take()->error();
  CHECK(failure.reason.code() == caors::make_error_code(caors::errc::out_of_memory));
  CHECK(failure.issue == request_issue::budget_limit);
  char report[256];
  auto text = failure.format_fault(report);
  CHECK(text.starts_with("stage=buffer issue=budget_limit code="));
  CHECK(text.ends_with(" required=64 available=0 line=0 column=0"));
  char small[] = "keep";
  CHECK(failure.format_fault(small).empty());
  CHECK(std::string_view(small, 4) == "keep");
  auto compile = request_error{caors::errc::invalid_argument,
                               request_stage::shader_module,
                               0,
                               0,
                               request_issue::invalid_shader,
                               42,
                               7};
  CHECK(compile.format_fault(report).ends_with(" line=42 column=7"));
  CHECK(failure.required == 64);
  CHECK(failure.available == 0);
  auto ref = target.ref();
  auto access = d.query_access(ref).value();
  CHECK(access.direct == map_access::none);
  CHECK(access.copy_dst);
  CHECK_FALSE(access.copy_src);
  CHECK(peer.query_access(ref).failed());
  auto submit = [&] {
    auto encoder = d.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(ref, 0, 64).ok());
    auto cmd = std::move(encoder).finish().value();
    REQUIRE(d.default_queue().submit(cmd).observer);
    return impl::latest_commands;
  };
  auto* slow = submit();
  auto* fast = submit();
  target.reset();
  CHECK(d.query_access(ref).failed());
  CHECK(d.memory_usage().value().resources.in_flight == 64);
  fast->safe = true;
  root.poll();
  CHECK(d.memory_usage().value().resources.in_flight == 64);
  slow->safe = true;
  root.poll();
  CHECK(d.memory_usage().value().resources.backing == 0);
  auto image_request =
      d.request_texture({4, 4, 1, 1, texture_format::rgba8_unorm, texture_usage::copy_dst});
  root.poll();
  CHECK(image_request.try_take()->ok());
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
  CHECK(d.memory_usage().failed());
}

TEST_CASE("暂存切片按实际使用归还，独立大块与空闲页分别释放", "[transfer]") {
  using namespace granit::gpu::detail;
  memory_limits limits;
  limits.staging = memory_pool::page_size * 3;
  memory_pool pool(limits);
  auto create = [](std::uint64_t bytes, memory_account& account) {
    auto* page = new native_resource;
    if (!page->charge.reserve(account, bytes, 0))
      page->code = caors::errc::out_of_memory;
    return page;
  };
  auto acquire = [&](std::unique_ptr<upload_slice>& slot, std::uint64_t bytes) {
    return pool.upload(slot, bytes, 256, create, [](const auto&) { return true; });
  };
  {
    std::unique_ptr<upload_slice> buffer, image, gap;
    auto write = [](const auto&) { return true; };
    REQUIRE(pool.upload(buffer, 4, 4, create, write) == caors::errc::success);
    REQUIRE(pool.upload(image, 16, 16, create, write) == caors::errc::success);
    REQUIRE(pool.upload(gap, 12, 4, create, write) == caors::errc::success);
    CHECK(image->page == buffer->page);
    CHECK(image->offset == 16);
    CHECK(gap->page == image->page);
    CHECK(gap->offset == 4);
  }
  std::unique_ptr<upload_slice> slow, fast, next, large, denied;
  constexpr auto page = memory_pool::page_size;
  REQUIRE(acquire(fast, 4) == caors::errc::success);
  REQUIRE(acquire(slow, 12) == caors::errc::success);
  CHECK(slow->page == fast->page);
  CHECK(slow->offset == 256);
  CHECK(pool.snapshot().staging.logical == 16);
  CHECK(pool.snapshot().staging.reusable == page - 512);
  fast.reset();
  REQUIRE(acquire(next, 8) == caors::errc::success);
  CHECK(next->offset == 0);
  CHECK(pool.snapshot().staging.backing == page);
  REQUIRE(acquire(large, 2 * page) == caors::errc::success);
  CHECK(pool.snapshot().staging.backing == page * 3);
  transfer_issue rejection{};
  large->page->buffer->charge.flight(true);
  CHECK(pool.upload(
            denied, page, 256, create, [](const auto&) { return true; }, 1, &rejection) ==
        caors::errc::out_of_memory);
  CHECK(rejection == transfer_issue::busy);
  large->page->buffer->charge.flight(false);
  CHECK(pool.upload(
            denied, page, 256, create, [](const auto&) { return true; }, 1, &rejection) ==
        caors::errc::out_of_memory);
  CHECK(rejection == transfer_issue::budget_limit);
  CHECK(acquire(denied, page) == caors::errc::out_of_memory);
  CHECK_FALSE(denied);
  large.reset();
  CHECK(pool.snapshot().staging.backing == page);
  slow.reset();
  next.reset();
  CHECK(pool.snapshot().staging.reusable == page);
  CHECK(pool.snapshot().staging.logical == 0);
  pool.trim(false);
  CHECK(pool.snapshot().staging.backing == 0);
  CHECK(texture_bytes({4, 4, 3, 3}) == 252);
  CHECK(texture_bytes({4, 4, 3, 3, texture_format::rgba16_float}) == 504);
  CHECK(texture_bytes({UINT32_MAX, UINT32_MAX, 2, 1}) == 0);
}

TEST_CASE("格式大小与用途显式区分未知值和无颜色附件", "[transfer]") {
  static_assert(vertex_format_size(vertex_format::float1) == 4 &&
                vertex_format_size(vertex_format::float2) == 8 &&
                vertex_format_size(vertex_format::float3) == 12 &&
                vertex_format_size(vertex_format::float4) == 16 &&
                vertex_format_size(vertex_format::unorm8x4) == 4);
  static_assert(index_format_size(index_format::uint16) == 2 &&
                index_format_size(index_format::uint32) == 4);
  static_assert(vertex_format_size(static_cast<vertex_format>(255)) == 0 &&
                index_format_size(static_cast<index_format>(255)) == 0);
  for (auto f : {texture_format::rgba8_unorm, texture_format::bgra8_unorm}) {
    CHECK(is_present_format(f));
    CHECK(is_color_format(f));
    CHECK(texture_format_size(f) == 4);
  }
  CHECK(is_depth_format(texture_format::depth32_float));
  CHECK(texture_format_size(texture_format::depth32_float) == 4);
  CHECK_FALSE(is_present_format(texture_format::rgba16_float));
  CHECK(is_color_format(texture_format::rgba16_float));
  for (auto f : {texture_format::none, static_cast<texture_format>(255)}) {
    CHECK_FALSE(is_present_format(f));
    CHECK_FALSE(is_color_format(f));
    CHECK_FALSE(is_depth_format(f));
    CHECK(texture_format_size(f) == 0);
    CHECK(impl::texture_bytes({4, 4, 1, 1, f}) == 0);
  }
}

static_assert(!std::is_copy_constructible_v<upload_batch>);
static_assert(!std::is_copy_constructible_v<mapping_lease>);

TEST_CASE("批量上传限制、纹理边界与部分初始化在提交时复核", "[transfer]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto pending = d.request_buffer({16, buffer_usage::copy_dst});
  auto texture_request =
      d.request_texture({3, 2, 1, 1, texture_format::rgba8_unorm, texture_usage::copy_dst});
  root.poll();
  auto dst = std::move(*pending.try_take()).value();
  auto image = std::move(*texture_request.try_take()).value();
  std::array<std::byte, 32> data{};
  auto batch = d.create_upload_batch().value();
  CHECK(std::move(batch).finish().failed());
  batch = d.create_upload_batch().value();
  auto initial = batch.remaining();
  for (auto region :
       {texture_region{1, 0, 0, 0, 1, 1}, texture_region{0, 1, 0, 0, 1, 1},
        texture_region{0, 0, UINT32_MAX, 0, 1, 1}, texture_region{0, 0, 2, 1, 2, 1}}) {
    CHECK(batch.upload_texture(image.ref(), region, {}, data).failed());
  }
  for (auto layout :
       {data_layout{UINT64_MAX, 16}, data_layout{4, UINT64_MAX}, data_layout{0, 11}}) {
    CHECK(batch.upload_texture(image.ref(), {0, 0, 0, 0, 3, 2}, layout, data).failed());
  }
  CHECK(batch.remaining().operations == initial.operations);
  REQUIRE(batch.upload_texture(image.ref(), {0, 0, 1, 1, 1, 1}, {}, data).ok());
  impl::latest_commands->safe = true;
  auto patch = std::move(batch).finish().value();
  auto q = d.default_queue();
  auto missing = q.submit(patch);
  CHECK(missing.issue == submit_issue::uninitialized_read);
  CHECK(missing.status == submit_status::rejected_reusable);
  CHECK_FALSE(missing.retry_after_poll());
  batch = d.create_upload_batch().value();
  REQUIRE(batch.upload_texture(image.ref(), {0, 0, 0, 0, 3, 2}, {4, 16}, data).ok());
  auto bytes = std::span(data).first(4);
  for (unsigned i = 1; i < initial.operations; ++i)
    REQUIRE(batch.upload_buffer(dst.ref(), 0, bytes).ok());
  CHECK(batch.upload_buffer(dst.ref(), 0, bytes).error().issue == transfer_issue::batch_limit);
  impl::latest_commands->safe = true;
  auto cmd = std::move(batch).finish().value();
  dst.reset();
  CHECK(q.submit(cmd).status == submit_status::accepted);
  CHECK(q.submit(patch).status == submit_status::accepted);
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("映射独占录制，取消、刷新失败与关闭不发布无效写入", "[transfer]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto dest = d.request_buffer({64, buffer_usage::copy_dst});
  auto pending = d.request_buffer({64, buffer_usage::copy_src, memory_intent::upload, true});
  auto* native = impl::last_buffer;
  root.poll();
  auto src = std::move(*pending.try_take()).value();
  auto dst = std::move(*dest.try_take()).value();
  auto map = [&] { return d.request_mapping(src.ref(), map_access::write, 8, 16); };
  CHECK(d.request_mapping(src.ref(), map_access::write, 4, 16).try_take()->failed());
  CHECK(d.request_mapping(src.ref(), map_access::write, 8, 60).try_take()->failed());
  CHECK(d.request_mapping(src.ref(), map_access::read, 8, 16).try_take()->failed());
  auto cancelled = map();
  root.poll();
  cancelled.cancel();
  root.poll();
  CHECK(cancelled.try_take()->failed());
  auto acquire = [&] {
    auto request = map();
    REQUIRE_FALSE(request.try_take());
    root.poll();
    return std::move(*request.try_take()).value();
  };
  auto lease = acquire();
  CHECK(map().try_take()->error().reason.code() == caors::make_error_code(caors::errc::pending));
  auto encoder = d.create_command_encoder().value();
  CHECK(encoder.copy_buffer(src.ref(), 8, dst.ref(), 0, 16).failed());
  auto moved = std::move(lease);
  CHECK(lease.write().failed());
  REQUIRE(moved.write().value().size() == 16);
  REQUIRE(std::move(moved).commit().ok());
  CHECK(std::move(moved).commit().failed());
  CHECK(encoder.copy_buffer(src.ref(), 8, dst.ref(), 0, 16).ok());
  auto cmd = std::move(encoder).finish().value();
  CHECK(map().try_take()->failed());
  cmd.reset();
  root.poll();
  auto failed = acquire();
  native->code = caors::errc::backend_failure;
  CHECK(std::move(failed).commit().failed());
  native->code = caors::errc::success;
  auto verify = [&] {
    auto copy = d.create_command_encoder().value();
    REQUIRE(copy.copy_buffer(src.ref(), 8, dst.ref(), 0, 16).ok());
    auto bad = std::move(copy).finish().value();
    CHECK(d.default_queue().submit(bad).issue == submit_issue::uninitialized_read);
    bad.reset();
    root.poll();
  };
  verify();
  REQUIRE(acquire().commit().ok());
  {
    auto abandoned = acquire();
    CHECK(abandoned.write().ok());
  }
  verify();
  auto held = acquire();
  root.request_close();
  root.poll();
  CHECK_FALSE(root.close_status().drained());
  CHECK(d.close_status().blocked_on() == close_blocker::mapping_lease);
  CHECK(held.write().failed());
  CHECK(std::move(held).commit().failed());
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("映射交付前释放所有者、交付后丢失设备均可排空", "[transfer]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto open = [&] {
    auto pending = d.request_buffer({64, buffer_usage::copy_src, memory_intent::upload, true});
    root.poll();
    return std::move(*pending.try_take()).value();
  };
  auto src = open();
  auto late = d.request_mapping(src.ref(), map_access::write, 0, 16);
  root.poll();
  src.reset();
  REQUIRE(late.try_take()->failed());
  root.poll();
  CHECK(d.memory_usage().value().resources.backing == 0);
  src = open();
  auto* native = impl::last_buffer;
  auto request = d.request_mapping(src.ref(), map_access::write, 0, 16);
  root.poll();
  auto lease = std::move(*request.try_take()).value();
  src.reset();
  CHECK(lease.write().ok());
  native->lost = true;
  native->code = caors::errc::backend_failure;
  CHECK(std::move(lease).commit().failed());
  CHECK(d.close_status().device_lost());
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("新纹理上传拒绝缺级、重复与越界，跨设备不消费", "[transfer]") {
  auto root = create_instance().value();
  auto other = open_ready(root);
  auto d = open_ready(root);
  texture_desc desc{4, 4, 1, 2, texture_format::rgba8_unorm, texture_usage::copy_dst};
  std::array<std::byte, 80> bytes{};
  borrowed_texture_upload_source levels[] = {{1, 0, {64}, bytes}, {0, 0, {}, bytes}};
  CHECK_FALSE(texture_upload_request::begin_borrowed(d, desc, std::span(levels).first(1)));
  levels[0].layout.offset++;
  CHECK_FALSE(texture_upload_request::begin_borrowed(d, desc, levels));
  levels[0] = levels[1];
  CHECK_FALSE(texture_upload_request::begin_borrowed(d, desc, levels));
  levels[0] = {1, 0, {64}, bytes};
  auto op = texture_upload_request::begin_borrowed(d, desc, levels).value();
  auto wrong = op.try_take(other);
  REQUIRE(wrong);
  CHECK(wrong->failed());
  root.poll();
  CHECK_FALSE(op.try_take(d));
  REQUIRE(impl::latest_commands->uses.size() == 2);
  impl::latest_commands->safe = true;
  root.poll();
  auto result = op.try_take(d);
  REQUIRE(result);
  CHECK(result->ok());
  auto repeated = op.try_take(d);
  REQUIRE(repeated);
  CHECK(repeated->failed());
}

TEST_CASE("分批初始化只在最后一行完成后交付，取消与丢失均不续传", "[transfer]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  // 5 行按 256 字节对齐，模拟一次最多容纳 3 行，避免为状态机测试分配大图。
  latest->max_slice = 3 * 256;
  texture_desc desc{4, 5, 1, 1, texture_format::rgba8_unorm, texture_usage::copy_dst};
  caors::vector<std::byte> bytes(4 * 5 * 4);
  borrowed_texture_upload_source level{0, 0, {}, bytes};
  auto op = texture_upload_request::begin_borrowed(d, desc, {&level, 1}).value();
  root.poll();
  REQUIRE_FALSE(op.try_take(d));
  auto* first = impl::latest_commands;
  REQUIRE(first->uses.size() == 1);
  CHECK(first->initializing_at_stage);
  CHECK(first->uses.front().region.y == 0);
  CHECK(first->uses.front().region.height == 2);
  REQUIRE_FALSE(op.try_take(d));
  CHECK(latest->submits == 1);
  SECTION("取消后释放源，已接纳工作仍可退休") {
    op.cancel();
    op.cancel();
    bytes.clear();
    first->safe = true;
    root.poll();
    auto failed = op.try_take(d);
    REQUIRE(failed);
    CHECK(failed->failed());
    CHECK(latest->submits == 1);
  }
  SECTION("设备丢失") {
    first->lost = first->mapping = true;
    root.poll();
    auto failed = op.try_take(d);
    REQUIRE(failed);
    CHECK(failed->failed());
    first->mapping = false;
    first->safe = true;
    root.poll();
  }
  SECTION("提前消费只交付最后一批，前序条带仍须成功") {
    REQUIRE_FALSE(op.try_take_queued(d));
    first->safe = true;
    root.poll();
    auto result = op.try_take_queued(d);
    REQUIRE(result);
    REQUIRE(result->ok());
    CHECK(d.contains(result->value().value.ref()));
    CHECK_FALSE(result->value().upload.status());
    CHECK(latest->submits == 2);
    CHECK(op.try_take(d)->failed());
    impl::latest_commands->safe = true;
    root.poll();
    REQUIRE(result->value().upload.status());
    CHECK(result->value().upload.status()->ok());
  }
  SECTION("尾行") {
    first->safe = true;
    root.poll();
    REQUIRE_FALSE(op.try_take(d));
    REQUIRE(latest->submits == 2);
    auto* last = impl::latest_commands;
    REQUIRE(last->uses.size() == 1);
    CHECK(last->uses.front().region.y == 2);
    CHECK(last->uses.front().region.height == 3);
    last->safe = true;
    root.poll();
    auto result = op.try_take(d);
    REQUIRE(result);
    CHECK(result->ok());
  }
}

TEST_CASE("压缩条带按块行推进，暂忙可重试，硬上限不足时终止", "[transfer]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  texture_desc desc{12, 12, 2, 2, texture_format::bc7_rgba_unorm, texture_usage::copy_dst};
  std::array<std::byte, 144> bytes{};
  borrowed_texture_upload_source sources[] = {
      {1, 1, {}, bytes}, {0, 1, {}, bytes}, {1, 0, {}, bytes}, {0, 0, {}, bytes}};
  auto op = texture_upload_request::begin_borrowed(d, desc, sources).value();
  root.poll();
  latest->max_slice = 255;
  SECTION("连一块行都无法暂存") {
    auto done = op.try_take(d);
    REQUIRE(done);
    CHECK(done->failed());
    CHECK(latest->submits == 0);
  }
  SECTION("恢复后完整遍历每层每级") {
    latest->staging_busy = true;
    CHECK_FALSE(op.try_take(d));
    CHECK(latest->submits == 0);
    latest->staging_busy = false;
    latest->max_slice = 256;
    for (unsigned layer = 0; layer < 2; ++layer) {
      for (unsigned mip = 0; mip < 2; ++mip) {
        auto height = 12u >> mip;
        for (unsigned y = 0; y < height; y += 4) {
          REQUIRE_FALSE(op.try_take(d));
          auto* work = impl::latest_commands;
          REQUIRE(work->uses.size() == 1);
          const auto& r = work->uses.front().region;
          CHECK(r.layer == layer);
          CHECK(r.mip == mip);
          CHECK(r.y == y);
          CHECK(r.height == std::min(4u, height - y));
          work->safe = true;
          root.poll();
        }
      }
    }
    auto done = op.try_take(d);
    REQUIRE(done);
    CHECK(done->ok());
  }
}

TEST_CASE("数组上传耗尽操作额度后续传，放弃交付不再发布", "[transfer]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  const auto baseline = impl::textures;
  texture_desc desc{1, 1, 257, 1, texture_format::rgba8_unorm, texture_usage::copy_dst};
  std::array<std::byte, 4> pixel{};
  caors::vector<borrowed_texture_upload_source> inputs;
  for (unsigned layer = 0; layer < desc.layers; ++layer)
    inputs.push_back({0, layer, {}, pixel});
  auto request = texture_upload_request::begin_borrowed(d, desc, inputs).value();
  inputs.clear();
  SECTION("创建前取消") {
    request.cancel();
    root.poll();
    CHECK(latest->submits == 0);
  }
  SECTION("末批完成后取消") {
    root.poll();
    REQUIRE_FALSE(request.try_take(d));
    auto* first = impl::latest_commands;
    REQUIRE(first->uses.size() == 256);
    CHECK(first->uses.back().region.layer == 255);
    first->safe = true;
    root.poll();
    REQUIRE_FALSE(request.try_take(d));
    auto* last = impl::latest_commands;
    REQUIRE(last->uses.size() == 1);
    CHECK(last->uses.front().region.layer == 256);
    last->safe = true;
    root.poll();
    request.cancel();
    CHECK(latest->submits == 2);
  }
  root.poll();
  CHECK(impl::textures == baseline);
  auto result = request.try_take(d);
  REQUIRE(result);
  CHECK(result->failed());
}
