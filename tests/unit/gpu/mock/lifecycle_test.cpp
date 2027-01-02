// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../../src/standard/shadow/caster_list.h"
#include "../../../support/forward_scene.h"
#include "../../../support/shaders/library.h"
#include "command/recording.h"
#include "command/timeline.h"
#include "device_borrow.h"
#include "pipeline/pipeline_cache.h"
#include "shader/formats/spirv.h"
#include <caors/diagnostics/log_buffer.h>
#include <caors/diagnostics/log_route.h>
#include <caors/execution/manual_executor.h>
#include <caors/platform/detection.h>
#include <granit/gpu/shader_library.h>
#include <granit/gpu/surface_source.h>
#include <granit/gpu/texture_upload.h>
#include <granit/integrations/caors/geometry_async.h>
#include <granit/integrations/caors/standard_async.h>
#include <granit/integrations/caors/texture_async.h>
#include <granit/render_graph/graph.h>
#include <granit/rendering/geometry_upload.h>
#include <granit/rendering/material.h>
#include <granit/rendering/pipeline.h>
#include <granit/standard/forward/opaque.h>
#include <granit/standard/picking/picking.h>
#include <granit/standard/text/text.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstring>

#include <algorithm>
#include <limits>
#include <new>
#include <thread>
#include <type_traits>

namespace granit::gpu::detail {

// 仅测试目标链接此实现。生产状态机使用相同的后端边界。
void name_object(native_task&, resource_record&, const char*) noexcept {}
profile_capabilities timestamp_caps(native_task&) noexcept {
  return {true, true, true, true, true};
}
struct native_task {
  std::shared_ptr<progress_channel> channel;
  bool depth_comparison{}, reject_sampled_depth{};
  unsigned comparison_samplers{};
  unsigned reject_shader{};
  submission_evidence admission{submission_evidence::accepted};
  std::uint64_t max_buffer_size{512};
  unsigned back_ccw{}, back_cw{}, bind_groups{}, buffers{};
  std::uint64_t buffer_upload_bytes{};
  std::uint64_t max_slice{UINT64_MAX};
  bool staging_busy{};
  bool ready{};
  bool busy{}, overlap_presented_views{};
  unsigned delay{}, retire_calls{}, submits{}, presents{};
  bool lose_on_retire{};
  bool quiet{};
  bool failed{};
};
namespace {
native_task* latest{};
unsigned live{};
}
native_resource* last_buffer{};
struct simulated_commands final : recorded_work {
  submission_evidence decision{submission_evidence::accepted};
  bool safe{};
  bool fail_pass{};
  unsigned markers{};
  pass_kind marked_pass{};
  char text[256]{};
  bool timestamps(profile_kind) noexcept override { return true; }
  void stamp(unsigned id, bool start_point) noexcept override {
    if (!start_point)
      samples.data[id - 1].duration = std::chrono::nanoseconds{42};
  }
  void marker(std::string_view label) noexcept override {
    ++markers;
    marked_pass = active;
    label.copy(text, sizeof(text) - 1);
    text[label.size()] = 0;
  }
  bool mapping{};
  bool lost{};
  bool invalid{};
  native_task* owner{};
  bool initializing_at_stage{};
  std::array<std::byte, 128> upload_prefix{};
  bool stage(command_use& use, const std::byte* input) noexcept override {
    if (owner && input && use.kind == access_kind::upload)
      owner->buffer_upload_bytes += use.size;
    if (input && use.kind == access_kind::upload)
      std::memcpy(upload_prefix.data(), input,
                  std::min<std::uint64_t>(use.size, upload_prefix.size()));
    initializing_at_stage = use.initializing;
    if (!owner || use.kind != access_kind::upload_texture)
      return true;
    if (!owner->staging_busy && use.size <= owner->max_slice)
      return true;
    rejection = owner->staging_busy ? transfer_issue::busy : transfer_issue::budget_limit;
    stage_error = caors::errc::out_of_memory;
    return false;
  }
  bool pass(pass_action, const command_use*, std::uint32_t, std::uint32_t,
            std::uint32_t) noexcept override {
    return !fail_pass;
  }
  void encode(const command_use&, std::uint64_t) noexcept override {}
  bool finish() noexcept override { return true; }
  submission_evidence start(native_task& task) noexcept override {
    ++task.submits;
    return decision;
  }
  evidence inspect() noexcept override {
    if (mapping)
      return {caors::errc::success, false, lost, false};
    if (invalid)
      return {caors::errc::backend_failure, true};
    if (safe && decision == submission_evidence::accepted)
      return {caors::errc::success, true};
    return {{}, safe};
  }
  void retire() noexcept override { uses.clear(); }
};
simulated_commands* latest_commands{};
std::unique_ptr<recorded_work> begin_commands(native_task& task) noexcept {
  latest_commands = new (std::nothrow) simulated_commands;
  if (latest_commands) {
    latest_commands->owner = &task;
    latest_commands->decision = task.admission;
    latest_commands->rendering = true;
    latest_commands->max_bind_groups = binding_limits{}.groups;
  }
  return std::unique_ptr<recorded_work>(latest_commands);
}
native_resource* create_buffer(native_task& task, buffer_desc d, memory_account& account) noexcept {
  ++task.buffers;
  struct host_buffer final : native_resource {
    std::byte data[64]{};
    caors::errc begin_map(std::byte*& out) noexcept override {
      out = data;
      return caors::errc::success;
    }
    caors::errc end_map(bool flush) noexcept override {
      return flush ? code : caors::errc::success;
    }
  };
  last_buffer = new (std::nothrow) host_buffer;
  if (last_buffer && d.require_mapping && d.size <= 64)
    last_buffer->direct = d.memory == memory_intent::upload ? map_access::write : map_access::read;
  if (last_buffer && !last_buffer->reserve(account, d.size, d.size))
    last_buffer->code = caors::errc::out_of_memory;
  return last_buffer;
}
unsigned textures{};
struct image final : native_resource {
  image() { ++textures; }
  ~image() override { --textures; }
};
texture_format_caps format_caps(native_task& task, texture_format format) noexcept {
  if (task.depth_comparison && format == texture_format::depth32_float)
    return {texture_usage::render_attachment | texture_usage::sampled, false, true, false, 1};
  return {texture_usage::render_attachment, false, false, false, 1};
}
caors::errc check_image(native_task& task, texture_desc desc) noexcept {
  if (task.reject_sampled_depth && desc.format == texture_format::depth32_float &&
      desc.usage == (texture_usage::sampled | texture_usage::render_attachment))
    return caors::errc::unsupported;
  return caors::errc::success;
}
native_resource* create_texture(native_task&, texture_desc d, memory_account& account) noexcept {
  auto* result = new (std::nothrow) image;
  if (result && !result->reserve(account, texture_bytes(d), texture_bytes(d)))
    result->code = caors::errc::out_of_memory;
  return result;
}
native_resource* create_view(native_task&, native_resource&, texture_view_desc) noexcept {
  return new (std::nothrow) native_resource;
}
native_resource* create_sampler(native_task& task, sampler_desc desc) noexcept {
  if (desc.compare == compare_mode::less_equal && desc.min_filter == filter_mode::linear &&
      desc.mag_filter == filter_mode::linear)
    ++task.comparison_samplers;
  return new (std::nothrow) native_resource;
}
caors::errc import_driver_cache(native_task&, std::span<const std::byte>) noexcept {
  return caors::errc::unsupported;
}
caors::result<caors::byte_buffer> export_driver_cache(native_task&) noexcept {
  return caors::unexpected{caors::error{caors::errc::unsupported}};
}
const shader_format_ops& target_shader_ops() noexcept {
  return shader_format_ops_v<shader_format::spirv>;
}
unsigned module_creations{};
native_resource* last_module{};
native_resource* create_shader(native_task& task, shader_code) noexcept {
  ++module_creations;
  if (task.reject_shader && --task.reject_shader == 0)
    return nullptr;
  last_module = new (std::nothrow) native_resource;
  return last_module;
}
unsigned binding_creations{};
native_resource* last_binding{};
binding_limits query_binding_limits(native_task&) noexcept { return {}; }
unsigned pipeline_creations{};
native_resource* last_pipeline{};
native_resource* create_pipeline(native_task& task, const resource_record& record,
                                 const resource_params&) {
  ++pipeline_creations;
  const auto& raster = record.bindings->pipeline->raster;
  if (raster.cull == cull_mode::back) {
    if (raster.front == front_face::clockwise)
      ++task.back_cw;
    else
      ++task.back_ccw;
  }
  last_pipeline = new native_resource;
  return last_pipeline;
}
native_resource* create_bindings(native_task& task, const resource_record& record) {
  if (record.kind == request_stage::bind_group)
    ++task.bind_groups;
  ++binding_creations;
  last_binding = new native_resource;
  return last_binding;
}
native_chain* configure_target(native_task& owner, const surface_target&,
                               swapchain_desc desc) noexcept {
  struct test_chain final : native_chain {
    native_task& task;
    explicit test_chain(native_task& source) : task(source) {}
    bool retire() noexcept override {
      ++task.retire_calls;
      lost |= task.lose_on_retire;
      if (!task.delay)
        return true;
      task.busy = --task.delay != 0;
      return !task.busy;
    }
    acquire_error acquire(resource_record&) noexcept override { return {}; }
    present_receipt present() noexcept override {
      ++task.presents;
      return {present_disposition::queued, target_state::ready, {}};
    }
  };
  auto* gen = new test_chain(owner);
  gen->actual = desc;
  gen->overlap_presented_views = owner.overlap_presented_views;
  if (desc.mode != present_mode::fifo)
    gen->code = caors::errc::unsupported;
  return gen;
}
bool presentation_busy(native_task& task) noexcept { return task.busy; }
unsigned supported_sources() noexcept { return bit(surface_kind::canvas); }
caors::errc bind_target(surface_target& t) noexcept {
  return t.selector().empty() ? caors::errc::invalid_argument : caors::errc::success;
}
void unbind_target(surface_target&) noexcept {}
caors::result<surface_caps> inspect_target(native_task&, const surface_target& t) noexcept {
  if (t.canvas_key)
    return caors::unexpected{caors::error{caors::errc::unsupported}};
  return caps_builder::make(true, false, false, false);
}
native_task* prepare(device_desc, bool, native_task*, presentation,
                     const std::shared_ptr<progress_channel>& channel) noexcept {
  latest = new (std::nothrow) native_task{};
  if (latest) {
    latest->channel = channel;
    ++live;
  }
  return latest;
}
progress advance(native_task& task, bool closing, bool&) noexcept {
  if (closing)
    return {task.quiet ? close_blocker::none : close_blocker::callback};
  if (task.failed)
    return {close_blocker::cleanup, caors::errc::backend_failure, request_stage::device};
  return {task.ready ? close_blocker::none : close_blocker::callback,
          {},
          request_stage::device,
          {task.max_buffer_size, 16384, 2048}};
}
void dispose(native_task* task) noexcept {
  --live;
  delete task;
}
} // namespace granit::gpu::detail

namespace {
using namespace granit::gpu;
using granit::gpu::detail::latest;
using granit::gpu::detail::live;

static_assert(!std::is_copy_constructible_v<surface>);
static_assert(std::is_trivially_copyable_v<surface_source>);
static_assert(!std::is_default_constructible_v<surface_source>);

TEST_CASE("唤醒只提示推进，多个操作独立计数，关闭后继续排空", "[lifecycle]") {
  unsigned calls{};
  progress_callback hook{&calls, [](void* p) noexcept { ++*static_cast<unsigned*>(p); }};
  auto root = create_instance({.progress = hook}).value();
  auto other = create_instance().value();
  auto request = root.request_device();
  auto channel = latest->channel;
  REQUIRE(channel);
  CHECK_FALSE(root.pending_wakeup());
  channel->pending += 2;
  CHECK(root.pending_wakeup());
  CHECK_FALSE(other.pending_wakeup());
  latest->ready = true;
  channel->complete();
  CHECK(calls == 1);
  CHECK(root.pending_wakeup());
  CHECK_FALSE(request.try_take());
  root.poll();
  auto device = request.try_take();
  REQUIRE(device);
  REQUIRE(device->ok());
  root.request_close();
  CHECK_FALSE(root.close_status().drained());
  channel->complete();
  CHECK(calls == 2);
  CHECK_FALSE(root.pending_wakeup());
  latest->quiet = true;
  root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("窗口来源复制与切换保留对应平台数据", "[lifecycle]") {
  int host{}, window{};
  detail::surface_target target{surface_source::win32(&host, &window)};
  REQUIRE(target.source.kind() == surface_kind::win32);
  CHECK(target.win32().instance == &host);
  CHECK(target.win32().window == &window);
  target.source = surface_source::xcb(&host, 0xffffffffu);
  REQUIRE(target.source.kind() == surface_kind::xcb);
  CHECK(target.xcb().connection == &host);
  CHECK(target.xcb().window == 0xffffffffu);
  target.source = surface_source::wayland(&host, &window);
  REQUIRE(target.source.kind() == surface_kind::wayland);
  CHECK(target.wayland().display == &host);
  CHECK(target.wayland().surface == &window);
  target.source = surface_source::canvas("#left");
  auto copy = target;
  REQUIRE(copy.source.kind() == surface_kind::canvas);
  CHECK(copy.selector() == "#left");
}

TEST_CASE("来源声明、跨实例引用与异步选取期间的窗口排空", "[lifecycle]") {
  auto headless = create_instance().value();
  CHECK(headless.create_surface(surface_source::canvas("#left")).failed());
  surface_kind wrong[] = {surface_kind::win32};
  CHECK(create_instance({wrong}).failed());
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  kinds[0] = surface_kind::win32;
  CHECK(root.create_surface(surface_source::canvas("")).failed());
  auto left = root.create_surface(surface_source::canvas("#left")).value();
  auto right = root.create_surface(surface_source::canvas("#right")).value();
  surface_ref refs[] = {left.ref(), right.ref()};
  CHECK(headless.request_device({.required_surfaces = refs}).try_take()->failed());
  auto opening = root.request_adapter({.required_surfaces = refs});
  refs[0] = {};
  auto* task = latest;
  left.notify_lost();
  CHECK(opening.try_take()->failed());
  root.poll();
  CHECK_FALSE(left.close_status().drained());
  task->quiet = true;
  root.poll();
  root.poll();
  CHECK(left.close_status().drained());
  CHECK_FALSE(right.close_status().drained());
  CHECK(root.request_adapter({.required_surfaces = refs}).try_take()->failed());
  refs[0] = left.ref();
  CHECK(root.request_device({.required_surfaces = refs}).try_take()->failed());
  auto ready = root.request_device({.required_surfaces = std::span(refs).subspan(1)});
  latest->ready = true;
  latest->quiet = true;
  root.poll();
  right.request_close();
  CHECK(ready.try_take()->failed());
  root.request_close();
  for (unsigned i = 0; i < 5; ++i)
    root.poll();
  CHECK(root.close_status().drained());
  CHECK(live == 0);
}
static_assert(!std::is_copy_constructible_v<device>);
static_assert(!std::is_copy_constructible_v<instance>);
static_assert(!std::is_copy_constructible_v<device_request>);

namespace {
caors::task<await_result<device, request_error>> await_open(device_request opening) {
  co_return co_await std::move(opening);
}
} // namespace

TEST_CASE("直接等待独占请求，立即失败保留领域错误", "[lifecycle][async]") {
  caors::async_runtime runtime;
  caors::manual_executor render{1, 0};
  auto task = runtime.root_scope().spawn(await_open({}), caors::executor_ref{render}).value();
  REQUIRE(render.poll() == 1);
  auto result = std::move(task).try_get().value();
  REQUIRE(result.failed());
  CHECK(std::get<request_error>(result.error()).issue == request_issue::empty);
  CHECK(runtime.drained());
  render.close();
}

TEST_CASE("初始化中取消、席位不足和关闭均须排空生产者", "[lifecycle][async]") {
  const auto mode = GENERATE(0, 1, 2, 3);
  caors::async_runtime runtime;
  caors::manual_executor render{2, mode == 1 ? 0u : 2u};
  auto root = create_instance().value();
  auto task = runtime.root_scope()
                  .spawn(await_open(root.request_device()), caors::executor_ref{render})
                  .value();
  if (mode == 3)
    runtime.close();
  REQUIRE(render.poll() == 1);
  if (mode == 0) {
    REQUIRE(task.request_cancel());
    CHECK(render.poll() == 1);
  }
  if (mode != 3)
    CHECK_FALSE(runtime.drained());
  runtime.close();
  root.request_close();
  latest->ready = true;
  root.poll();
  if (mode == 2) {
    // 设备推进不会替执行器恢复协程。重复关闭也不能产生第二次投递。
    root.request_close();
    root.poll();
    CHECK_FALSE(task.ready());
    CHECK(render.poll() == 1);
  }
  CHECK(render.poll() == 0);
  auto result = std::move(task).try_get().value();
  REQUIRE(result.failed());
  if (mode == 3)
    CHECK(std::get<caors::submit_error>(result.error()) == caors::submit_error::closed);
  else if (mode == 2)
    CHECK(std::get<request_error>(result.error()).reason.code() ==
          caors::make_error_code(caors::errc::cancelled));
  else
    CHECK(std::get<caors::operation_failure>(result.error()).code ==
          (mode == 0 ? caors::operation_errc::cancelled : caors::operation_errc::no_permit));
  CHECK(runtime.drained());
  CHECK_FALSE(root.close_status().drained());
  latest->quiet = true;
  root.poll();
  CHECK(root.close_status().drained());
  render.close();
}

TEST_CASE("取消、缓存成功和移交按取值点排序", "[lifecycle]") {
  for (bool ready : {false, true}) {
    auto root = create_instance().value();
    auto opening = root.request_device();
    latest->ready = ready;
    root.poll();
    opening.cancel();
    auto outcome = opening.try_take();
    REQUIRE(outcome);
    REQUIRE(outcome->failed());
    CHECK(outcome->error().reason.code() == caors::make_error_code(caors::errc::cancelled));
    latest->ready = true;
    root.request_close();
    root.poll();
    CHECK_FALSE(root.close_status().drained());
    CHECK(root.close_status().blocked_on() == close_blocker::callback);
    latest->quiet = true;
    root.poll();
    CHECK(root.close_status().drained());
    CHECK(live == 0);
  }
}

TEST_CASE("旧请求失败后重试，迟到回调与设备丢失各自结算", "[lifecycle]") {
  auto root = create_instance().value();
  auto opening = root.request_device();
  auto* old = latest;
  CHECK_FALSE(opening.try_take());
  old->failed = true;
  root.poll();
  opening.cancel();
  auto failure = opening.try_take();
  REQUIRE(failure);
  REQUIRE(failure->failed());
  CHECK(failure->error().stage == request_stage::device);
  CHECK(failure->error().reason.code() == caors::make_error_code(caors::errc::backend_failure));
  opening = root.request_device();
  latest->ready = true;
  root.poll();
  auto ready = opening.try_take();
  REQUIRE(ready);
  REQUIRE(ready->ok());
  auto owner = std::move(*ready).value();
  auto queue = owner.default_queue();
  opening.cancel();
  old->quiet = true;
  root.poll();
  CHECK(live == 1);
  CHECK(queue.check(owner, queue_operation::graphics).ok());
  latest->failed = true;
  root.poll();
  CHECK(owner.error().failed());
  CHECK(queue.check(owner, queue_operation::compute).failed());
  root.request_close();
  CHECK_FALSE(root.close_status().drained());
  latest->quiet = true;
  root.poll();
  CHECK(owner.close_status().drained());
  CHECK(root.close_status().drained());
  CHECK(root.close_status().error().failed());
  CHECK(live == 0);
}

TEST_CASE("丢弃观察者不丢失清理，超过单轮预算仍能排空", "[lifecycle]") {
  auto root = create_instance().value();
  for (int i = 0; i < 65; ++i) {
    auto pending = root.request_adapter();
    latest->quiet = true;
  }
  auto moved = std::move(root);
  moved.request_close();
  moved.poll();
  CHECK_FALSE(moved.close_status().drained());
  moved.poll();
  moved.poll();
  CHECK(moved.close_status().drained());
  CHECK(live == 0);
}

TEST_CASE("设备缓存成功后在移交前丢失，不能交付失效对象", "[lifecycle]") {
  auto root = create_instance().value();
  auto opening = root.request_device();
  latest->ready = true;
  root.poll();
  latest->failed = true;
  root.poll();
  auto result = opening.try_take();
  REQUIRE(result);
  REQUIRE(result->failed());
  CHECK(result->error().stage == request_stage::device);
  latest->quiet = true;
  root.request_close();
  root.poll();
  CHECK(root.close_status().drained());
  CHECK(live == 0);
}
} // namespace

namespace {
using namespace granit::gpu;
namespace impl = granit::gpu::detail;
struct signal {
  impl::evidence update{};
  impl::submission_evidence admission{impl::submission_evidence::accepted};
  int calls{};
  int retired{};
  int destroyed{};
  std::uint64_t budget{};
};
struct staging_page {
  std::array<std::byte, 4096> bytes{};
  std::size_t& charged;
  explicit staging_page(std::size_t& budget) : charged(budget) { charged += bytes.size(); }
  ~staging_page() { charged -= bytes.size(); }
};
struct controlled final : impl::execution {
  signal& input;
  std::shared_ptr<staging_page> payload;
  controlled(signal& s, std::shared_ptr<staging_page> resource)
      : input(s), payload(std::move(resource)) {}
  ~controlled() override { ++input.destroyed; }
  impl::submission_evidence start(impl::native_task&) noexcept override {
    ++input.calls;
    return input.admission;
  }
  bool timed_inspect(std::uint64_t ns, impl::evidence& out) noexcept override {
    input.budget = ns;
    out = input.update;
    return true;
  }
  impl::evidence inspect() noexcept override { return input.update; }
  void retire() noexcept override {
    ++input.retired;
    payload.reset();
  }
};
impl::batch record(signal& s, std::shared_ptr<staging_page> data = {}) {
  return std::make_unique<controlled>(s, std::move(data));
}
device open_ready(instance& root, std::uint64_t max_buffer_size = 0) {
  auto opening = root.request_device();
  if (max_buffer_size)
    latest->max_buffer_size = max_buffer_size;
  latest->ready = latest->quiet = true;
  root.poll();
  return std::move(*opening.try_take()).value();
}
#include "completion.inc"
#include "forward.inc"
#include "graph.inc"
#include "picking_text.inc"
#include "presentation.inc"
#include "reflection.inc"
#include "rendering.inc"
#include "transfer.inc"
}

#include "commands.inc"
#include "pipeline.inc"
#include "profiling.inc"
#include "readback.inc"
#include "resources.inc"
