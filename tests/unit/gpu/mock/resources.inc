// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

namespace {
TEST_CASE("缓冲区校验失败、取消和设备排空不会交付旧资源", "[resource]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  buffer_desc desc{256, buffer_usage::copy_dst};
  auto bad = gpu.request_buffer(desc);
  impl::last_buffer->code = caors::errc::out_of_memory;
  auto good = gpu.request_buffer(desc);
  root.poll();
  REQUIRE(bad.try_take()->failed());
  auto ready = good.try_take();
  REQUIRE((ready && ready->ok()));
  auto owner = std::move(*ready).value();
  auto ref = owner.ref();
  REQUIRE(gpu.contains(ref));
  auto cancelled = gpu.request_buffer(desc);
  auto* delayed = impl::last_buffer;
  delayed->pending = 1;
  cancelled.cancel();
  root.request_close();
  root.poll();
  CHECK_FALSE(gpu.contains(ref));
  CHECK_FALSE(root.close_status().drained());
  delayed->pending = 0;
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
  owner.reset();
  CHECK(cancelled.try_take()->failed());
}
}

namespace {
TEST_CASE("诊断只复制实际持有路径，完成不等于安全退休", "[diagnostics]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  texture_desc desc{4, 4, 1, 1, {}, texture_usage::render_attachment};
  std::string label = "临时纹理";
  auto pending = gpu.request_texture(desc, label);
  label.assign("changed");
  root.poll();
  auto image = std::move(*pending.try_take()).value();
  auto id = image.ref();
  resource_info rows[3]{};
  CHECK(gpu.inspect(id, {}).value().truncated);
  CHECK(peer.inspect(id, rows).failed());
  CHECK(gpu.inspect(texture_ref{}, rows).failed());
  REQUIRE(gpu.inspect(id, rows).value().written == 1);
  auto saved = rows[0];
#if GRANIT_ENABLE_GPU_DEBUG_LABELS || GRANIT_ENABLE_GPU_PROFILING
  CHECK(std::string_view(saved.debug_name.data()) == "临时纹理");
#else
  CHECK(!saved.debug_name[0]);
#endif
  CHECK(saved.id != 0);
  CHECK(saved.public_ids == 1);
  CHECK(saved.logical_bytes == 64);
  CHECK(saved.backing_bytes == 64);
  auto idle = [&] { return granit::gpu::detail::device_borrow::texture_idle(gpu, id); };
  CHECK(idle());
  auto request = gpu.request_texture_view(id);
  CHECK_FALSE(idle());
  root.poll();
  auto view = std::move(*request.try_take()).value();
  CHECK_FALSE(idle());
  auto short_read = gpu.inspect(view.ref(), std::span(rows).first(1)).value();
  CHECK(short_read.written == 1);
  CHECK(short_read.truncated);
  CHECK(rows[1].id == 0);
  auto view_id = rows[0].id;
  CHECK(view_id != saved.id);
  auto encoder = gpu.create_command_encoder().value();
  REQUIRE(encoder.begin_render_pass(view.ref()).ok());
  REQUIRE(encoder.end_pass().ok());
  auto command = std::move(encoder).finish().value();
  view.reset();
  CHECK_FALSE(idle());
  image.reset();
  CHECK_FALSE(idle());
  auto replacement = gpu.request_texture(desc);
  root.poll();
  auto next = std::move(*replacement.try_take()).value();
  REQUIRE(gpu.inspect(next.ref(), rows).value().written == 1);
  CHECK(rows[0].id != saved.id);
  CHECK(gpu.inspect(id, rows).failed());
  next.reset();
  auto snapshot = command.inspect(std::span(rows).first(2)).value();
  REQUIRE(snapshot.written == 2);
  CHECK_FALSE(snapshot.truncated);
  CHECK(rows[0].id == view_id);
  CHECK(rows[0].kind == request_stage::texture_view);
  CHECK_FALSE(rows[0].retained_by);
  CHECK(rows[1].retained_by == 0);
  CHECK(rows[1].id == saved.id);
  CHECK(rows[1].kind == request_stage::texture);
  CHECK(rows[0].public_ids == 0);
  CHECK(rows[1].public_ids == 0);
  auto queue = gpu.default_queue();
  auto submitted = queue.submit(command);
  REQUIRE(submitted.observer);
  CHECK(command.inspect(rows).failed());
  auto point = submitted.observer->point();
  CHECK(peer.default_queue().inspect(point, rows).failed());
  auto* work = impl::latest_commands;
  work->mapping = true;
  root.poll();
  REQUIRE(submitted.observer->status()->ok());
  REQUIRE(queue.inspect(point, rows).value().written == 2);
  CHECK(rows[1].id == saved.id);
  CHECK(gpu.memory_usage().value().resources.backing == 64);
  work->mapping = false;
  work->safe = true;
  root.poll();
  CHECK(queue.inspect(point, rows).value().written == 0);
  CHECK(gpu.memory_usage().value().resources.backing == 0);
  root.request_close();
  for (unsigned i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
  CHECK(queue.inspect(point, rows).failed());
  CHECK(saved.public_ids == 1);
  CHECK(rows[1].id == saved.id);
}

TEST_CASE("视图在请求时保活纹理，最后一份视图释放才回收", "[resource]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  texture_desc d{};
  d.width = 32;
  d.height = 8;
  d.layers = 2;
  d.mip_levels = 6;
  d.usage = texture_usage::sampled;
  auto pending = gpu.request_texture(d);
  root.poll();
  auto image = std::move(*pending.try_take()).value();
  auto id = image.ref();
  REQUIRE(impl::textures == 1);
  CHECK(gpu.request_texture_view(id, {0, 1, 0, 1, view_dimension::cube}).try_take()->failed());
  CHECK(gpu.request_texture_view(id, {6}).try_take()->failed());
  CHECK(gpu.request_texture_view(id, {0, 0, 2}).try_take()->failed());
  CHECK(gpu.request_texture_view(id, {1, UINT32_MAX}).try_take()->failed());
  auto a = gpu.request_texture_view(id, {5, 0, 1});
  auto b = gpu.request_texture_view(id);
  image.reset();
  CHECK_FALSE(gpu.contains(id));
  CHECK(impl::textures == 1);
  root.poll();
  auto first = std::move(*a.try_take()).value();
  auto second = std::move(*b.try_take()).value();
  CHECK(gpu.contains(first.ref()));
  first.reset();
  CHECK(impl::textures == 1);
  second.reset();
  CHECK(impl::textures == 0);
  d.usage = texture_usage::copy_src;
  auto copy = gpu.request_texture(d);
  root.poll();
  auto only = std::move(*copy.try_take()).value();
  CHECK(gpu.request_texture_view(only.ref()).try_take()->failed());
  root.request_close();
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
  CHECK(impl::textures == 0);
}
}

namespace {
TEST_CASE("采样器 LOD 边界在公共入口校验", "[resource]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  constexpr auto inf = std::numeric_limits<float>::infinity();
  constexpr auto nan = std::numeric_limits<float>::quiet_NaN();
  auto reject = [&](float lo, float hi) {
    auto result = gpu.request_sampler({.min_lod = lo, .max_lod = hi}).try_take();
    REQUIRE(result);
    REQUIRE(result->failed());
    CHECK(result->error().stage == request_stage::sampler);
  };
  reject(-1, 1);
  reject(0, -1);
  reject(2, 1);
  reject(nan, 1);
  reject(0, nan);
  reject(inf, inf);
  reject(0, inf);
  reject(-inf, 0);
  CHECK(sampler_desc{}.min_lod == 0);
  CHECK(sampler_desc{}.max_lod == 32);
  for (auto desc : {sampler_desc{.max_lod = 0}, sampler_desc{.max_lod = .25f},
                    sampler_desc{.min_lod = 1}, sampler_desc{.min_lod = 2, .max_lod = 2}}) {
    auto request = gpu.request_sampler(desc);
    root.poll();
    auto result = request.try_take();
    REQUIRE(result);
    CHECK(result->ok());
  }
  root.request_close();
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("采样器过滤和寻址校验，取消后仍可重试", "[resource]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  sampler_desc d{};
  d.address_w = static_cast<address_mode>(255);
  auto invalid = gpu.request_sampler(d).try_take();
  REQUIRE(invalid);
  REQUIRE(invalid->failed());
  CHECK(invalid->error().stage == request_stage::sampler);
  auto cancelled = gpu.request_sampler();
  cancelled.cancel();
  auto good = gpu.request_sampler();
  root.poll();
  CHECK(cancelled.try_take()->failed());
  auto result = good.try_take();
  REQUIRE(result);
  REQUIRE(result->ok());
  auto id = result->value().ref();
  CHECK(gpu.contains(id));
  root.request_close();
  CHECK_FALSE(gpu.contains(id));
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
}
}

namespace {
TEST_CASE("模块目标不符和损坏指令在调用后端前拒绝", "[resource]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto wrong =
      gpu.request_shader_module(shader_code::from_native<shader_format::wgsl>("")).try_take();
  REQUIRE(wrong);
  REQUIRE(wrong->failed());
  CHECK(wrong->error().issue == request_issue::wrong_shader_target);
  auto empty =
      gpu.request_shader_module(shader_code::from_native<shader_format::spirv>({})).try_take();
  REQUIRE(empty);
  REQUIRE(empty->failed());
  CHECK(empty->error().issue == request_issue::invalid_shader);
  std::uint32_t words[] = {0x07230203, 0x10600, 0, 4, 0, 0};
  for (auto last : {0u, 0xffff0001u, 0x10011u, 0x10036u, 0x10038u}) {
    words[5] = last;
    auto failed =
        gpu.request_shader_module(shader_code::from_native<shader_format::spirv>(words)).try_take();
    REQUIRE(failed);
    REQUIRE(failed->failed());
    CHECK(failed->error().issue == request_issue::invalid_shader);
  }
  root.request_close();
  root.poll();
  CHECK(root.close_status().drained());
}
}

namespace {
TEST_CASE("立方体存储与视图分别校验尺寸、层数和设备域", "[resource]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  texture_desc d{};
  d.width = 4;
  d.height = 2;
  d.layers = 7;
  d.usage = texture_usage::sampled;
  d.cube_compatible = true;
  CHECK(gpu.request_texture(d).try_take()->failed());
  d.height = 4;
  d.layers = 5;
  CHECK(gpu.request_texture(d).try_take()->failed());
  d.layers = 7;
  auto pending = gpu.request_texture(d);
  root.poll();
  auto image = std::move(*pending.try_take()).value();
  auto id = image.ref();
  texture_view_desc faces{0, 1, 1, 6, view_dimension::cube};
  CHECK(peer.request_texture_view(id, faces).try_take()->failed());
  for (unsigned count : {0u, 5u, 7u})
    CHECK(
        gpu.request_texture_view(id, {0, 1, 0, count, view_dimension::cube}).try_take()->failed());
  CHECK(gpu.request_texture_view(id, {0, 1, 2, 6, view_dimension::cube}).try_take()->failed());
  CHECK(gpu.request_texture_view(id, {0, 1, 0, 6, view_dimension::d2}).try_take()->failed());
  CHECK(gpu.request_texture_view(id, {0, 1, 0, 1, static_cast<view_dimension>(99)})
            .try_take()
            ->failed());
  auto cube = gpu.request_texture_view(id, faces);
  auto array = gpu.request_texture_view(id, {0, 1, 0, 1, view_dimension::d2_array});
  root.poll();
  REQUIRE(cube.try_take()->ok());
  REQUIRE(array.try_take()->ok());
  image.reset();
  CHECK(gpu.request_texture_view(id, faces).try_take()->failed());
}
}
