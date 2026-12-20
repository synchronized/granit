// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../packaging/gpu/pipeline_words.h"
#include "../../support/shaders/portable.h"
#include "command/recording.h"
#include "command/timeline.h"
#include "pipeline/pipeline_cache.h"
#include <caors/execution/manual_executor.h>
#include <granit/gpu/shader_library.h>
#include <granit/gpu/surface_source.h>
#include <granit/integrations/caors/gpu_async.h>
#include <granit/render_graph/graph.h>
#include <granit/rendering/geometry.h>
#include <granit/rendering/material.h>
#include <granit/rendering/pipeline.h>
#include <granit/standard/picking/picking.h>
#include <granit/standard/text/text.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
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
  bool ready{};
  bool busy{};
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
  bool stage(command_use&, const std::byte*) noexcept override { return true; }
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
std::unique_ptr<recorded_work> begin_commands(native_task&) noexcept {
  latest_commands = new (std::nothrow) simulated_commands;
  if (latest_commands) {
    latest_commands->rendering = true;
    latest_commands->max_bind_groups = binding_limits{}.groups;
  }
  return std::unique_ptr<recorded_work>(latest_commands);
}
native_resource* create_buffer(native_task&, buffer_desc d, memory_account& account) noexcept {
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
native_resource* create_texture(native_task&, texture_desc d, memory_account& account) noexcept {
  auto* result = new (std::nothrow) image;
  if (result && !result->reserve(account, texture_bytes(d), texture_bytes(d)))
    result->code = caors::errc::out_of_memory;
  return result;
}
native_resource* create_view(native_task&, native_resource&, texture_view_desc) noexcept {
  return new (std::nothrow) native_resource;
}
native_resource* create_sampler(native_task&, sampler_desc) noexcept {
  return new (std::nothrow) native_resource;
}
caors::errc import_driver_cache(native_task&, std::span<const std::byte>) noexcept {
  return caors::errc::unsupported;
}
caors::result<caors::byte_buffer> export_driver_cache(native_task&) noexcept {
  return caors::unexpected{caors::error{caors::errc::unsupported}};
}
shader_format shader_target() noexcept { return shader_format::spirv; }
unsigned module_creations{};
native_resource* last_module{};
native_resource* create_shader(native_task&, shader_code) noexcept {
  ++module_creations;
  last_module = new (std::nothrow) native_resource;
  return last_module;
}
unsigned binding_creations{};
native_resource* last_binding{};
binding_limits query_binding_limits(native_task&) noexcept { return {}; }
unsigned pipeline_creations{};
native_resource* last_pipeline{};
native_resource* create_pipeline(native_task&, const resource_record&, const resource_params&) {
  ++pipeline_creations;
  last_pipeline = new native_resource;
  return last_pipeline;
}
native_resource* create_bindings(native_task&, const resource_record&) {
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
  if (desc.mode != present_mode::fifo)
    gen->code = caors::errc::unsupported;
  return gen;
}
bool presentation_busy(native_task& task) noexcept { return task.busy; }
unsigned supported_sources() noexcept { return bit(surface_kind::canvas); }
caors::errc bind_target(surface_target&, std::string_view name) noexcept {
  return name.empty() ? caors::errc::invalid_argument : caors::errc::success;
}
void unbind_target(surface_target&) noexcept {}
caors::result<surface_caps> inspect_target(native_task&, const surface_target& t) noexcept {
  if (t.id)
    return caors::unexpected{caors::error{caors::errc::unsupported}};
  return caps_builder::make(true, false, false, false);
}
native_task* prepare(device_desc, bool, native_task*, presentation) noexcept {
  latest = new (std::nothrow) native_task{};
  if (latest)
    ++live;
  return latest;
}
progress advance(native_task& task, bool closing, bool&) noexcept {
  if (closing)
    return {task.quiet ? close_blocker::none : close_blocker::callback};
  if (task.failed)
    return {close_blocker::cleanup, caors::errc::backend_failure, request_stage::device};
  return {
      task.ready ? close_blocker::none : close_blocker::callback, {}, request_stage::device, {512}};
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
TEST_CASE("来源声明、跨实例引用与异步选取期间的窗口排空", "[lifecycle]") {
  auto headless = create_instance().value();
  CHECK(headless.create_surface(from_canvas("#left")).failed());
  surface_kind wrong[] = {surface_kind::win32};
  CHECK(create_instance({wrong}).failed());
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  kinds[0] = surface_kind::win32;
  CHECK(root.create_surface(from_canvas("")).failed());
  auto left = root.create_surface(from_canvas("#left")).value();
  auto right = root.create_surface(from_canvas("#right")).value();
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
    CHECK_FALSE(task.ready());
    CHECK(render.poll() == 1);
  }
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
  impl::evidence inspect() noexcept override { return input.update; }
  void retire() noexcept override {
    ++input.retired;
    payload.reset();
  }
};
impl::batch record(signal& s, std::shared_ptr<staging_page> data = {}) {
  return std::make_unique<controlled>(s, std::move(data));
}
device open_ready(instance& root) {
  auto opening = root.request_device();
  latest->ready = latest->quiet = true;
  root.poll();
  return std::move(*opening.try_take()).value();
}
TEST_CASE("反射绑定预检复用实际设备的阶段与布局额度", "[lifecycle]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    shader_binding vs[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::vertex, 16}};
    shader_binding fs[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 32}};
    reflected_entry pair[] = {{"vs", shader_stage::vertex, vs}, {"fs", shader_stage::fragment, fs}};
    CHECK(d.check_shader_bindings(pair).ok());
    impl::binding_limits caps;
    caps.total[0] = 1;
    CHECK(impl::check_shader_bindings(caps, pair) == caors::errc::success);
    fs[0].group = 1;
    CHECK(impl::check_shader_bindings(caps, pair) == caors::errc::unsupported);
    fs[0].group = 0;
    fs[0].kind = binding_kind::read_only_storage;
    CHECK(d.check_shader_bindings(pair).error().code() ==
          caors::make_error_code(caors::errc::invalid_argument));
    fs[0].kind = binding_kind::uniform_buffer;
    fs[0].min_size = d.binding_limits().max_uniform_binding_size + 1;
    CHECK(d.check_shader_bindings(pair).error().code() ==
          caors::make_error_code(caors::errc::unsupported));
    std::array<shader_binding, 13> many{};
    for (unsigned i = 0; i < many.size(); ++i)
      many[i] = {i % 4, i, binding_kind::uniform_buffer, shader_stage::fragment, 16};
    pair[1].bindings = std::span(many).first(12);
    CHECK(d.check_shader_bindings(pair).ok());
    pair[1].bindings = many;
    CHECK(d.check_shader_bindings(pair).error().code() ==
          caors::make_error_code(caors::errc::unsupported));
    shader_binding buffer[] = {{0, 0, binding_kind::storage_buffer, shader_stage::compute, 16}};
    reflected_entry cs[] = {{"cs", shader_stage::compute, buffer}};
    CHECK(d.check_shader_bindings(cs).ok());
    buffer[0].group = 1;
    CHECK(d.check_shader_bindings(cs).failed());
    CHECK(d.check_shader_bindings({}).failed());
    CHECK(d.check_shader_bindings(std::span(pair).first(1)).failed());
    d.request_close();
    CHECK(d.check_shader_bindings(cs).error().code() ==
          caors::make_error_code(caors::errc::cancelled));
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("拾取拒绝损坏编号，区分背景、失败和提交后换代", "[lifecycle]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto peer = open_ready(root);
    auto d = open_ready(root);
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16}};
    shader_member members[] = {{"tint", 0, 0, 0, 16, 16}};
    reflected_entry entries[] = {{"main", shader_stage::fragment, bindings, members}};
    reflected_entry vs[] = {{"main", shader_stage::vertex}},
                    fs[] = {{"main", shader_stage::fragment}};
    shader_artifact code[] = {
        {"sample", shader_code::validated_spirv(portable::sample_words),
         shader_reflection::create(entries).value()},
        {"pick_vertex", shader_code::validated_spirv(portable::pick_vertex_words),
         shader_reflection::create(vs).value()},
        {"canvas_solid", shader_code::validated_spirv(portable::canvas_solid_words),
         shader_reflection::create(fs).value()}};
    auto lib = shader_library::load(code).value();
    rd::parameter_desc fields[] = {{1, "color", "tint", caors::vec4{1, 0, 0, 1}}};
    rd::material_instance material(rd::material_template::create({.family = "m",
                                                                  .library = lib,
                                                                  .shader = "sample",
                                                                  .entry = "main",
                                                                  .binding = 0,
                                                                  .parameters = fields})
                                       .value());
    auto wrong_device = material.prepare(d).value();
    REQUIRE(material.try_publish(peer, wrong_device)->error() ==
            rd::material_issue::device_mismatch);
    CHECK(material.try_publish(d, wrong_device)->error() == rd::material_issue::stale);
    auto candidate = material.prepare(d).value();
    auto pending = d.request_buffer({36, buffer_usage::vertex | buffer_usage::copy_dst});
    auto submitted = latest->submits;
    for (int i = 0; i < 12 && latest->submits == submitted; ++i) {
      root.poll();
      REQUIRE_FALSE(material.try_publish(d, candidate));
      CHECK(material.current(d).error() == rd::material_issue::not_ready);
    }
    REQUIRE(latest->submits == submitted + 1);
    impl::latest_commands->safe = true;
    root.poll();
    auto published = material.try_publish(d, candidate);
    REQUIRE(published);
    REQUIRE(published->ok());
    CHECK(published->value().revision() == material.revision());
    published.reset();
    CHECK(material.try_publish(d, candidate)->error() == rd::material_issue::stale);
    auto owner = rd::geometry_buffer::adopt(d, std::move(*pending.try_take()).value()).value();
    auto encoder = d.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(owner.ref(), 0, 36).ok());
    auto clear = std::move(encoder).finish().value();
    REQUIRE(d.default_queue().submit(clear).observer);
    impl::latest_commands->safe = true;
    root.poll();
    rd::vertex_stream streams[] = {{owner, 0, 12}};
    rd::vertex_attribute attrs[] = {{0, 0, 0, vertex_format::float3}};
    rd::primitive parts[] = {{rd::geometry::create(d, 3, streams, attrs).value(), 0, 3, 0}};
    rd::object item;
    item.bounds = caors::math::sphere{{0, 0, 0}, 1};
    item.levels = {{0, rd::mesh::create(d, parts, 1).value()}};
    item.materials = {material.current(d).value()};
    rd::scene world(1);
    auto id = world.replace({1, 0}, {&item, 1}).value().front();
    rd::visibility camera;
    caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                 {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
    REQUIRE(camera.consume(world.publish().value(), clip, {0, 0, 10}).ok());
    auto list = rd::draw_list::collect(d, camera).value();
    caors::math::mat4_t<float> vp{1.f};
    REQUIRE(rd::pick_request::begin(peer, lib, list, vp, {1, 1}, {}).error() ==
            rd::pick_issue::device_mismatch);
    auto background = rd::pick_request::begin(d, lib, {}, vp, {1, 1}, {}).value();
    REQUIRE_FALSE(background.try_take(d, world)->value());
    auto wrong = rd::pick_request::begin(d, lib, list, vp, {1, 1}, {}).value();
    CHECK(wrong.try_take(peer, world)->error() == rd::pick_issue::device_mismatch);
    for (unsigned mode = 0; mode < 5; ++mode) {
      CAPTURE(mode);
      auto job = rd::pick_request::begin(d, lib, list, vp, {1, 1}, {}).value();
      bool read = false;
      for (int i = 0; i < 32 && !read; ++i) {
        auto before = latest->submits;
        REQUIRE_FALSE(job.try_take(d, world));
        if (latest->submits != before) {
          auto* op = impl::latest_commands;
          op->safe = true;
          if (op->output) {
            read = true;
            std::byte bytes[] = {std::byte{1}, std::byte{}, std::byte{}, std::byte{}};
            if (mode == 0)
              bytes[0] = std::byte{};
            if (mode == 2)
              bytes[3] = std::byte{255};
            if (mode != 3)
              op->output->copy(bytes);
            if (mode == 4)
              REQUIRE(world.replace({2, 0}, {&item, 1}).ok());
          }
        }
        root.poll();
      }
      REQUIRE(read);
      auto hit = job.try_take(d, world);
      REQUIRE(hit);
      if (mode == 0)
        CHECK_FALSE(hit->value());
      if (mode == 1)
        CHECK(hit->value() == id);
      if (mode == 2)
        CHECK(hit->error() == rd::pick_issue::invalid_id);
      if (mode == 3)
        CHECK(hit->error() == rd::pick_issue::readback_failed);
      if (mode == 4)
        CHECK(hit->error() == rd::pick_issue::stale_object);
    }
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("字形上传按整批发布，同键不允许改写覆盖率", "[lifecycle]") {
  namespace rd = granit::rendering;
  using enum rd::text_issue;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    REQUIRE(rd::text_atlas::create(d, {2, 5, 1}).failed());
    REQUIRE(rd::text_atlas::create(d, {UINT32_MAX, UINT32_MAX, 1}).failed());
    auto atlas = rd::text_atlas::create(d, {4, 4, 1}).value();
    std::byte pixels[5]{};
    rd::glyph_bitmap data[] = {{{1, 0}, 2, 2, -1, 2, 3, pixels}, {{1, 1}, 0, 0, 0, 0}};
    rd::canvas_list list;
    rd::positioned_glyph run[] = {{{1, 0}, {1, 2}}, {{1, 1}, {4, 2}}, {{2, 0}, {5, 2}}};
    REQUIRE(atlas.upload(peer, data).error().reason == device_mismatch);
    data[0].row_bytes = SIZE_MAX;
    REQUIRE(atlas.upload(d, data).error().reason == invalid_parameter);
    data[0].row_bytes = 3;
    {
      auto abandoned = atlas.upload(d, data);
      REQUIRE(abandoned.ok());
      REQUIRE(atlas.upload(d, data).error().reason == busy);
    }
    auto job = atlas.upload(d, data).value();
    REQUIRE(atlas.append_to(list, run).error().key == data[0].key);
    auto complete = [&](rd::glyph_upload& request, bool fail) {
      impl::latest_commands = nullptr;
      for (int i = 0; i < 12; ++i) {
        root.poll();
        auto done = request.try_take(d);
        if (done)
          return *done;
        if (impl::latest_commands) {
          impl::latest_commands->safe = true;
          impl::latest_commands->invalid = fail;
          impl::latest_commands = nullptr;
        }
      }
      FAIL("上传未终止");
    };
    REQUIRE(complete(job, false).ok());
    REQUIRE(job.try_take(d)->error().reason == stale);
    REQUIRE(atlas.append_to(list, run).error().key == run[2].key);
    REQUIRE(list.batch_count() == 0);
    REQUIRE(atlas.append_to(list, std::span(run).first(2)).ok());
    REQUIRE(list.batch_count() == 1);
    run[1].density = 0;
    REQUIRE(atlas.append_to(list, std::span(run).first(2)).error().reason == invalid_parameter);
    pixels[2] = std::byte{1};
    auto repeat = atlas.upload(d, data).value();
    REQUIRE(repeat.try_take(d)->ok());
    pixels[3] = std::byte{1};
    REQUIRE(atlas.upload(d, data).error().reason == conflict);
    data[0].key.font_key = 2;
    REQUIRE(atlas.upload(d, data).error().reason == budget);
    auto other = rd::text_atlas::create(d, {4, 4, 1}).value();
    auto failed = other.upload(d, data).value();
    REQUIRE(complete(failed, true).error().reason == upload_failed);
    run[1].density = 1;
    REQUIRE(other.append_to(list, std::span(run).subspan(1, 1)).error().reason == missing);
    REQUIRE(other.append_to(list, std::span(run).last(1)).error().reason == missing);
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("深度附件保留按提交顺序校验，拒绝跨设备和不匹配的视图", "[lifecycle]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    constexpr auto depth = texture_format::depth32_float;
    auto make = [&](device& owner, texture_format format, std::uint32_t width) {
      auto req = owner.request_texture({width, 8, 1, 1, format, texture_usage::render_attachment});
      root.poll();
      auto image = std::move(*req.try_take()).value();
      auto pending = owner.request_texture_view(image.ref(), {});
      root.poll();
      return std::move(*pending.try_take()).value();
    };
    auto bad = d.request_texture({8, 8, 1, 1, depth, texture_usage::copy_src});
    root.poll();
    REQUIRE(bad.try_take()->failed());
    auto color = make(d, texture_format::rgba8_unorm, 8);
    auto z = make(d, depth, 8);
    auto small = make(d, depth, 4);
    auto foreign = make(peer, depth, 8);
    auto e = d.create_command_encoder().value();
    CHECK(e.begin_render_pass(z.ref()).failed());
    CHECK(e.begin_render_pass({}, attachment_load::clear, {}, {z.ref()}).failed());
    CHECK(e.begin_depth_pass({}).failed());
    CHECK(e.begin_depth_pass({foreign.ref()}).failed());
    CHECK(e.begin_depth_pass({color.ref()}).failed());
    CHECK(e.begin_depth_pass({z.ref(), attachment_load::clear, -1.f}).failed());
    for (auto ref : {small.ref(), foreign.ref(), color.ref()})
      CHECK(e.begin_render_pass(color.ref(), attachment_load::clear, {}, {ref}).failed());
    CHECK(e.begin_render_pass(color.ref(), attachment_load::clear, {},
                              {z.ref(), attachment_load::clear, 1.25f})
              .failed());
    bool depth_only = GENERATE(false, true);
    auto record_depth = [&](attachment_load load) {
      if (depth_only) {
        REQUIRE(e.begin_depth_pass({z.ref(), load}).ok());
        CHECK(e.begin_depth_pass({z.ref()}).failed());
      } else {
        REQUIRE(e.begin_render_pass(color.ref(), attachment_load::clear, {}, {z.ref(), load}).ok());
      }
      REQUIRE(e.end_pass().ok());
      auto cmd = std::move(e).finish().value();
      e = d.create_command_encoder().value();
      return cmd;
    };
    auto* preserve_work = impl::latest_commands;
    auto preserve = record_depth(attachment_load::load);
    auto* clear_work = impl::latest_commands;
    auto clear = record_depth(attachment_load::clear);
    auto q = d.default_queue();
    auto rejected = q.submit(preserve);
    CHECK(rejected.issue == submit_issue::uninitialized_read);
    CHECK(rejected.status == submit_status::rejected_reusable);
    z.reset();
    color.reset();
    REQUIRE(q.submit(clear).status == submit_status::accepted);
    clear_work->safe = true;
    root.poll();
    REQUIRE(q.submit(preserve).status == submit_status::accepted);
    preserve_work->safe = true;
    root.poll();
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("管线实例独立准备，历史只发布已完成的同代输出", "[lifecycle]") {
  namespace rd = granit::rendering;
  namespace rg = granit::render_graph;
  struct feature {
    bool* found;
    unsigned attempts{};
    rd::readiness prepare(const rd::feature_input& ctx) {
      *found = ctx.history.has_value();
      return attempts++ ? rd::readiness::ready : rd::readiness::pending;
    }
    bool build(const rd::feature_input&, rd::blackboard& board, rg::builder& graph) {
      rd::key<int> k;
      CHECK(board.put(k, 1));
      CHECK_FALSE(board.put(k, 2));
      CHECK(*board.get(k) == 1);
      auto pass = graph.add_pass("output").value();
      auto buf = graph.create_buffer("buf", 16, buffer_usage::copy_dst).value();
      auto dst = graph.write(pass, buf, rg::write_mode::discard, {}, rg::coverage::full).value();
      return graph.output(dst).ok() &&
             graph
                 .record(pass, dst,
                         [](const auto& v, rg::recorder& r) { r.clear_buffer(v, {0, 16}); })
                 .ok();
    }
  };
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto peer = open_ready(root);
  bool found = false;
  rd::pipeline_definition def;
  def.add(rd::requirement::required, [&found](const device&) { return feature{&found}; });
  auto a = def.instantiate(d).value();
  auto b = def.instantiate(d).value();
  rd::frame f{1, 4, 8, 3, 2, texture_format::rgba8_unorm};
  rd::view observed;
  f.scene_view = &observed;
  CHECK(a.build(d, f).error().code == rd::pipeline_issue::invalid_frame);
  rd::scene world(1);
  REQUIRE(world.replace({1, 0}, {}).ok());
  auto source = world.publish().value();
  REQUIRE(observed.consume(source, {}, {4, 2}).ok());
  CHECK(a.build(d, f).error().code == rd::pipeline_issue::invalid_frame);
  REQUIRE(observed.consume(source, {}, {3, 2}).ok());
  CHECK(a.build(d, f).error().reason == rd::readiness::pending);
  auto first = a.build(d, f).value();
  CHECK(b.build(d, f).error().reason == rd::readiness::pending);
  auto other = b.build(d, f).value();
  f.scene_view = nullptr;
  auto req =
      d.request_texture({3, 2, 1, 1, f.format, texture_usage::copy_dst | texture_usage::sampled});
  root.poll();
  auto image = std::move(*req.try_take()).value();
  auto ref = image.ref();
  auto encoder = d.create_upload_batch().value();
  std::array<std::byte, 32> bytes{};
  REQUIRE(encoder.upload_texture(ref, {0, 0, 0, 0, 3, 2}, {4, 16}, bytes).ok());
  auto cmd = std::move(encoder).finish().value();
  auto submit = d.default_queue().submit(cmd);
  REQUIRE(submit.observer);
  auto& done = *submit.observer;
  CHECK_FALSE(a.publish_history(d, first, done, std::move(image)));
  impl::latest_commands->safe = true;
  root.poll();
  REQUIRE(done.status()->ok());
  CHECK_FALSE(a.publish_history(d, other, done, std::move(image)));
  CHECK_FALSE(a.publish_history(peer, first, done, std::move(image)));
  REQUIRE(a.publish_history(d, first, done, std::move(image)));
  ++f.serial;
  REQUIRE(b.build(d, f).ok());
  CHECK_FALSE(found);
  bool continuous = false;
  SECTION("正常连续帧") { continuous = true; }
  SECTION("跳帧") { ++f.serial; }
  SECTION("切镜") { f.cut = true; }
  SECTION("投影") { ++f.projection; }
  SECTION("相机") { ++f.camera; }
  SECTION("尺寸") { ++f.width; }
  {
    auto next = a.build(d, f).value();
    CHECK(found == continuous);
    CHECK(d.contains(ref) == continuous);
    ++f.serial;
    CHECK(a.build(d, f).ok());
    CHECK_FALSE(found);
    CHECK(d.contains(ref) == continuous);
  }
  CHECK_FALSE(d.contains(ref));
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("材质重发布按实际程序、附件和深度状态复用管线", "[lifecycle]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto* task = latest;
    auto view = [&] {
      auto image = d.request_texture({4, 4, 1, 1, {}, texture_usage::sampled});
      root.poll();
      auto owner = std::move(*image.try_take()).value();
      auto request = d.request_texture_view(owner.ref());
      root.poll();
      return std::move(*request.try_take()).value();
    };
    constexpr auto fs = shader_stage::fragment;
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, fs, 32},
                                 {0, 1, binding_kind::texture_2d, fs}};
    shader_member fields[] = {{"opacity", 0, 0, 0, 16, 16}, {"cutoff", 0, 0, 16, 16, 16}};
    reflected_entry fragment[] = {{"main", fs, bindings, fields}};
    reflected_entry vertex[] = {{"main", shader_stage::vertex}};
    auto layout = shader_reflection::create(fragment).value();
    shader_artifact code[] = {
        {"vs", shader_code::validated_spirv(portable::fullscreen_words),
         shader_reflection::create(vertex).value()},
        {"color", shader_code::validated_spirv(portable::mask_color_words), layout},
        {"shadow", shader_code::validated_spirv(portable::mask_shadow_words), layout},
        {"depth", shader_code::validated_spirv(portable::mask_depth_words),
         shader_reflection::create(portable::mask_depth_entries).value()}};
    auto lib = shader_library::load(code).value();
    auto make = [&](std::string_view name) {
      rd::parameter_desc values[] = {{1, "color", "opacity", caors::vec4{1}},
                                     {2, "limit", "cutoff", caors::vec4{0.5f}}};
      rd::resource_parameter_desc resources[] = {{3, "mask", binding_kind::texture_2d, {1}}};
      if (name == "depth") {
        values[0].member = "density";
        values[1].member = "threshold";
        resources[0].bindings = {3};
      }
      return rd::material_template::create({.family = "leaf",
                                            .library = lib,
                                            .shader = name,
                                            .entry = "main",
                                            .binding = name == "depth" ? 2u : 0u,
                                            .parameters = values,
                                            .resources = resources,
                                            .alpha = rd::alpha_parameters{1, 2}})
          .value();
    };
    auto definition = [&](std::string_view name) {
      return make(name)
          .with_program("depth", make("depth"))
          .value()
          .with_program("shadow", make("shadow"))
          .value();
    };
    rd::material_instance leaf(definition("color"));
    REQUIRE(leaf.set_alpha_mode(rd::alpha_mode::mask).ok());
    auto bind = [&] {
      auto image = view();
      rd::material_resources resource[] = {{3, image.ref()}};
      REQUIRE(leaf.edit(d, resource).ok());
    };
    auto publish = [&] {
      auto candidate = leaf.prepare(d).value();
      for (int i = 0; i < 24; ++i) {
        root.poll();
        auto before = task->submits;
        auto ready = candidate.poll(d);
        REQUIRE(ready.ok());
        if (task->submits != before)
          impl::latest_commands->safe = true;
        if (ready.value())
          break;
      }
      REQUIRE(leaf.publish(d, std::move(candidate)).ok());
      return leaf.current(d).value();
    };
    // 缓存持有弱引用，测试期间保留每份已交付的管线。
    std::vector<graphics_pipeline> owners;
    auto pipeline = [&](rd::material m, texture_format format, depth_state state) {
      auto request =
          rd::draw_pipeline_request::begin(d, m, lib, "vs", "main", format, state).value();
      for (int i = 0; i < 8; ++i) {
        root.poll();
        if (auto result = request.try_take(d)) {
          REQUIRE(result->ok());
          owners.push_back(std::move(*result).value());
          return;
        }
      }
      FAIL("绘制管线未就绪");
    };
    auto draw = [&](rd::material m) {
      pipeline(m, texture_format::rgba8_unorm, {});
      pipeline(m.program("depth").value(), texture_format::none, {compare_mode::less, true});
      pipeline(m.program("shadow").value(), texture_format::rgba8_unorm,
               {compare_mode::less, true});
    };
    auto count = impl::pipeline_creations;
    bind();
    auto first = publish();
    // 显式传入布局，确保失败来自联合预检，且不会向后端提交任何模块。
    auto before = impl::module_creations;
    auto reject = [&](binding_kind kind, std::uint64_t size, unsigned slot = 0) {
      shader_binding field[] = {{0, slot, kind, shader_stage::vertex, size}};
      reflected_entry input[] = {{"main", shader_stage::vertex, field}};
      shader_artifact changed[] = {{"vs", code[0].code, shader_reflection::create(input).value()}};
      auto candidate = shader_library::load(changed).value();
      bind_group_layout_ref groups[] = {first.layout()};
      auto result = rd::draw_pipeline_request::begin(d, first, candidate, "vs", "main",
                                                     texture_format::rgba8_unorm, {}, groups);
      REQUIRE(result.failed());
      CHECK(result.error() == rd::material_issue::incompatible);
      CHECK(impl::module_creations == before);
    };
    reject(binding_kind::uniform_buffer, 16, 2);
    reject(binding_kind::read_only_storage, 16);
    reject(binding_kind::uniform_buffer, d.binding_limits().max_uniform_binding_size + 1);
    draw(first);
    REQUIRE(impl::pipeline_creations == count + 3);
    REQUIRE(leaf.set(1, caors::vec4{1, 0, 0, 1}).ok());
    draw(publish());
    REQUIRE(leaf.set(2, caors::vec4{0.25f}).ok());
    draw(publish());
    bind();
    auto replacement = publish();
    CHECK(first.group() != replacement.group());
    draw(replacement);
    CHECK(impl::pipeline_creations == count + 3);
    // 只替换主入口的代码，两个附加程序保持原样。
    REQUIRE(leaf.migrate(definition("shadow")).value().applied);
    auto edited = publish();
    draw(edited);
    CHECK(impl::pipeline_creations == count + 4);
    pipeline(edited, texture_format::rgba8_unorm, {compare_mode::less, true});
    CHECK(impl::pipeline_creations == count + 4);
    pipeline(edited, texture_format::rgba8_unorm, {compare_mode::equal, false});
    pipeline(edited, texture_format::bgra8_unorm, {});
    CHECK(impl::pipeline_creations == count + 6);
    draw(first);
    CHECK(impl::pipeline_creations == count + 6);
  }
  root.request_close();
  for (int i = 0; i < 16; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("材质独立持有采样资源，混合修改失败回滚，最后一次清除解除设备关联", "[lifecycle]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  std::optional<rd::material_instance> survivor;
  {
    auto d = open_ready(root);
    auto* task = latest;
    auto peer = open_ready(root);
    auto resolve = [&](auto request) {
      root.poll();
      auto result = request.try_take();
      REQUIRE(result);
      REQUIRE(result->ok());
      return std::move(*result).value();
    };
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16},
                                 {0, 1, binding_kind::texture_2d, shader_stage::fragment},
                                 {0, 2, binding_kind::sampler, shader_stage::fragment}};
    shader_member members[] = {{"tint", 0, 0, 0, 16, 16}};
    reflected_entry entries[] = {{"main", shader_stage::fragment, bindings, members}};
    shader_artifact code[] = {{"sample", shader_code::validated_spirv(portable::sample_words),
                               shader_reflection::create(entries).value()}};
    rd::parameter_desc fields[] = {{1, "color", "tint", caors::vec4{1, 0, 0, 1}}};
    rd::resource_parameter_desc resources[] = {{101, "image", binding_kind::texture_2d, {1}},
                                               {202, "filter", binding_kind::sampler, {2}}};
    auto definition = rd::material_template::create({.family = "a",
                                                     .library = shader_library::load(code).value(),
                                                     .shader = "sample",
                                                     .entry = "main",
                                                     .binding = 0,
                                                     .parameters = fields,
                                                     .resources = resources})
                          .value();
    rd::material_instance a(definition), b(definition);
    auto view = [&](device& device, texture_usage usage) {
      auto image = resolve(device.request_texture({4, 4, 1, 1, {}, usage}));
      return resolve(device.request_texture_view(image.ref()));
    };
    auto texture = view(d, texture_usage::sampled);
    auto invalid = view(d, texture_usage::render_attachment);
    auto filter = resolve(d.request_sampler());
    auto foreign = resolve(peer.request_sampler());
    rd::material_resources inputs[] = {{101, texture.ref()}, {202, filter.ref()}};
    rd::material_resources mixed[] = {{101, texture.ref()}, {202, foreign.ref()}};
    rd::material_resources unavailable[] = {{101, invalid.ref()}};
    rd::parameter_edit values[] = {{1, caors::vec4{0, 0, 1, 1}}};
    auto revision = a.revision();
    CHECK(a.edit(d, mixed, values).error() == rd::material_issue::invalid_resource);
    CHECK(a.edit(d, unavailable).failed());
    rd::material_resources duplicate[] = {inputs[0], inputs[0]};
    rd::parameter_edit repeated[] = {values[0], values[0]};
    rd::parameter_edit wrong_type[] = {{1, 1.0f}};
    CHECK(a.edit(d, duplicate).failed());
    CHECK(a.edit(d, inputs, repeated).failed());
    CHECK(a.edit(d, inputs, wrong_type).failed());
    CHECK_FALSE(a.has_override(1).value());
    CHECK(a.revision() == revision);
    REQUIRE(a.edit(d, inputs, values).ok());
    REQUIRE(b.edit(d, inputs).ok());
    CHECK(a.revision() == revision + 1);
    REQUIRE(a.has_override(1).value());
    REQUIRE(a.prepare(d).ok());
    auto pending = a.prepare(d).value();
    REQUIRE(a.edit(d, inputs, values).ok());
    REQUIRE(a.edit(d, {inputs + 1, 1}).ok());
    REQUIRE(a.revision() == revision + 1);
    REQUIRE(a.edit(values).ok());
    REQUIRE(a.edit(d, {}, values).ok());
    REQUIRE(a.set(1, caors::vec4{0, 0, 1, 1}).ok());
    CHECK(a.edit(repeated).failed());
    CHECK(a.edit(wrong_type).failed());
    rd::parameter_edit clear[] = {{1, std::nullopt}};
    CHECK(a.edit(d, mixed, clear).failed());
    CHECK(a.has_override(1).value());
    CHECK(a.revision() == revision + 1);
    CHECK(a.prepare(d, inputs).failed());
    CHECK(a.prepare(peer).error() == rd::material_issue::device_mismatch);
    CHECK(pending.poll(d).ok());
    texture.reset();
    filter.reset();
    CHECK_FALSE(d.contains(std::get<texture_view_ref>(inputs[0].resource)));
    CHECK_FALSE(d.contains(std::get<sampler_ref>(inputs[1].resource)));
    CHECK(a.edit(d, inputs).failed());
    CHECK(b.edit(d, inputs).failed());
    CHECK(a.revision() == revision + 1);
    CHECK(pending.poll(d).ok());
    CHECK(a.clear_resource(0).failed());
    REQUIRE(a.clear_resource(101).ok());
    CHECK(pending.poll(d).error() == rd::material_issue::stale);
    CHECK(a.prepare(d).failed());
    CHECK(a.edit(peer, {mixed + 1, 1}).error() == rd::material_issue::device_mismatch);
    REQUIRE(a.clear_resource(202).ok());
    REQUIRE(a.edit(peer, {mixed + 1, 1}).ok());
    auto peer_view = view(peer, texture_usage::sampled);
    rd::material_resources temporary[] = {{101, peer_view.ref()}};
    REQUIRE(a.prepare(peer, temporary).ok());
    // 模拟新布局，图像参数换到两个新槽。原 View 与 Sampler 的公开 Ref 均已失效。
    shader_binding moved[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16},
                              {0, 3, binding_kind::sampler, shader_stage::fragment},
                              {0, 4, binding_kind::texture_2d, shader_stage::fragment},
                              {0, 5, binding_kind::texture_2d, shader_stage::fragment}};
    entries[0].bindings = moved;
    code[0].reflection = shader_reflection::create(entries).value();
    auto library = shader_library::load(code).value();
    rd::resource_parameter_desc mapped[] = {{202, "new_filter", binding_kind::sampler, {3}},
                                            {101, "new_image", binding_kind::texture_2d, {4, 5}}};
    auto build = [&] {
      return rd::material_template::create({.family = "a",
                                            .library = library,
                                            .shader = "sample",
                                            .entry = "main",
                                            .binding = 0,
                                            .parameters = fields,
                                            .resources = mapped});
    };
    auto compatible = build().value().with_program("extra", definition).value();
    mapped[0].id = 101;
    mapped[1].id = 303;
    auto incompatible = build().value();
    CHECK(definition.with_program("bad", incompatible).failed());
    auto original = b.revision();
    auto candidate = b.prepare(d).value();
    auto rejected = b.migrate(incompatible).value();
    CHECK_FALSE(rejected.applied);
    CHECK(rejected.incompatible == std::vector<rd::parameter_id>{101});
    CHECK(rejected.removed == std::vector<rd::parameter_id>{202});
    CHECK(b.revision() == original);
    CHECK(candidate.poll(d).ok());
    auto kept = b.migrate(compatible).value();
    REQUIRE(kept.applied);
    CHECK(kept.retained == std::vector<rd::parameter_id>{101, 202});
    CHECK(b.revision() == original + 1);
    CHECK(candidate.poll(d).error() == rd::material_issue::stale);
    CHECK(b.has_override(101).value());
    auto next = b.prepare(d).value();
    auto submitted = task->submits;
    for (int i = 0; i < 8; ++i) {
      root.poll();
      auto ready = next.poll(d);
      REQUIRE(ready.ok());
      if (ready.value())
        break;
      // 仅在新提交产生时访问命令。下次推进可能已退休上一条命令。
      if (task->submits > submitted) {
        impl::latest_commands->safe = true;
        submitted = task->submits;
      }
    }
    REQUIRE(b.publish(d, std::move(next)).ok());
    auto snapshot = b.current(d).value();
    auto extra = snapshot.program("extra").value();
    CHECK(extra.revision() == snapshot.revision());
    CHECK(extra.group() != snapshot.group());
    CHECK(snapshot.program("unknown").failed());
    CHECK(extra.program("extra").failed());

    // 主入口已完成，附加入口的上传仍在途。此时不能只发布主入口。
    auto partial = b.prepare(d).value();
    auto before = task->submits;
    for (int i = 0; i < 12 && task->submits < before + 2; ++i) {
      root.poll();
      REQUIRE_FALSE(partial.poll(d).value());
      if (task->submits == before + 1 && submitted == before) {
        impl::latest_commands->safe = true;
        submitted = task->submits;
      }
    }
    REQUIRE(task->submits == before + 2);
    CHECK(b.publish(d, std::move(partial)).error() == rd::material_issue::not_ready);
    CHECK_FALSE(b.try_publish(d, partial));
    CHECK(b.current(d).value().group() == snapshot.group());
    REQUIRE(b.set(1, caors::vec4{0, 0, 1, 1}).ok());
    impl::latest_commands->safe = true;
    root.poll();
    CHECK(b.try_publish(d, partial)->error() == rd::material_issue::stale);
    CHECK(partial.poll(d).error() == rd::material_issue::stale);
    CHECK(b.current(d).value().program("extra").value().group() == extra.group());
    REQUIRE(b.migrate(incompatible, rd::migration_policy::drop_incompatible).value().applied);
    CHECK_FALSE(b.has_override(101).value());
    CHECK(b.current(d).value().group() == snapshot.group());
    CHECK(b.current(d).value().program("extra").value().group() == extra.group());
    rd::material_resources peer_input[] = {{303, peer_view.ref()}};
    REQUIRE(b.edit(peer, peer_input).ok());
    REQUIRE(b.clear_resource(303).ok());
    REQUIRE(b.migrate(compatible).value().applied);
    REQUIRE(b.clear_resource(202).ok());
    REQUIRE(b.clear_resource(101).ok());
    auto last = b.revision();
    CHECK(b.clear_resource(101).ok());
    CHECK(b.revision() == last);
    CHECK(a.migrate(definition).value().applied);
    survivor.emplace(std::move(a));
  }
  root.request_close();
  for (int i = 0; i < 12; ++i)
    root.poll();
  CHECK(root.close_status().drained());
  REQUIRE(survivor->clear_resource(202).ok());
}

TEST_CASE("材质失败和迟到候选不撤回有效快照，设备预算按实际绑定寿命归还", "[lifecycle]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  device_desc options{};
  options.budget.resources = 32;
  auto opening = root.request_device(options);
  latest->ready = latest->quiet = true;
  root.poll();
  auto d = std::move(*opening.try_take()).value();
  {
    shader_binding bindings[] = {{0, 0, binding_kind::uniform_buffer, shader_stage::fragment, 16}};
    shader_member members[] = {{"tint", 0, 0, 0, 16, 16}};
    reflected_entry entries[] = {{"main", shader_stage::fragment, bindings, members}};
    shader_artifact code[] = {{"sample", shader_code::validated_spirv(portable::sample_words),
                               shader_reflection::create(entries).value()}};
    rd::parameter_desc fields[] = {{1, "color", "tint", caors::vec4{1, 0, 0, 1}}};
    auto definition = rd::material_template::create({.family = "a",
                                                     .library = shader_library::load(code).value(),
                                                     .shader = "sample",
                                                     .entry = "main",
                                                     .binding = 0,
                                                     .parameters = fields})
                          .value();
    rd::material_instance instance(definition), other(definition);
    auto prepare = [&] {
      auto candidate = instance.prepare(d).value();
      auto previous = latest->submits;
      for (int i = 0; i < 8 && latest->submits == previous; ++i) {
        root.poll();
        REQUIRE_FALSE(candidate.poll(d).value());
      }
      REQUIRE(latest->submits == previous + 1);
      impl::latest_commands->safe = true;
      root.poll();
      REQUIRE(candidate.poll(d).value());
      return candidate;
    };
    REQUIRE(instance.set(1, caors::vec4{1, 0, 0, 1}).ok());
    {
      auto stale = prepare();
      REQUIRE(instance.clear_override(1).ok());
      CHECK(instance.publish(d, std::move(stale)).error() == rd::material_issue::stale);
    }
    root.poll();
    auto first = prepare();
    REQUIRE(instance.clear_override(1).ok());
    CHECK(other.try_publish(d, first)->error() == rd::material_issue::stale);
    CHECK(other.publish(d, std::move(first)).error() == rd::material_issue::stale);
    REQUIRE(instance.publish(d, std::move(first)).ok());
    auto original = instance.current(d).value().group();
    auto late = prepare();
    CHECK(instance.set(1, caors::vec4{0, 0, 1, 1}).ok());
    auto blocked = instance.prepare(d).value();
    root.poll();
    CHECK(instance.try_publish(d, blocked)->error() == rd::material_issue::allocation_failed);
    CHECK(instance.try_publish(d, blocked)->error() == rd::material_issue::stale);
    CHECK(instance.try_publish(d, late)->error() == rd::material_issue::stale);
    CHECK(instance.current(d).value().group() == original);
    CHECK(instance.publish(d, std::move(late)).error() == rd::material_issue::stale);
    CHECK(late.poll(d).error() == rd::material_issue::stale);
    root.poll();
    auto next = prepare();
    auto moved = std::move(instance);
    CHECK(instance.try_publish(d, next)->error() == rd::material_issue::stale);
    REQUIRE(moved.try_publish(d, next)->ok());
    instance = std::move(moved);
    CHECK_FALSE(d.contains(original));
    CHECK(instance.current(d).value().revision() == instance.revision());
    auto published = instance.revision();
    REQUIRE(instance.clear_override(1).ok());
    CHECK(instance.current(d).value().revision() == published);
  }
  root.poll();
  CHECK(d.memory_usage().value().resources.backing == 0);
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("几何共享范围并核对布局、索引及材质槽", "[lifecycle]") {
  namespace rd = granit::rendering;
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto peer = open_ready(root);
  auto request = d.request_buffer({64, buffer_usage::index | buffer_usage::vertex});
  auto wrong = d.request_buffer({64, buffer_usage::storage});
  root.poll();
  auto rejected = std::move(*wrong.try_take()).value();
  CHECK(rd::geometry_buffer::adopt(d, std::move(rejected)).failed());
  CHECK(!rejected.empty());
  auto owner = std::move(*request.try_take()).value();
  auto id = owner.ref();
  rd::mesh model;
  {
    auto data = rd::geometry_buffer::adopt(d, std::move(owner)).value();
    rd::vertex_stream streams[] = {{data, 0, 16}};
    rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                    {1, 0, 12, rd::vertex_format::unorm8x4}};
    auto make = [&] { return rd::geometry::create(d, 3, streams, attrs); };
    auto triangles = make().value();
    attrs[1].location = 0;
    CHECK(make().failed());
    attrs[1].location = 1;
    attrs[1].stream = 1;
    CHECK(make().failed());
    attrs[1].stream = 0;
    attrs[1].offset = 16;
    CHECK(make().failed());
    attrs[1].offset = 12;
    streams[0].offset = UINT64_MAX - 3;
    CHECK(make().failed());
    streams[0].offset = 0;
    streams[0].stride = 0;
    CHECK(make().failed());
    streams[0].stride = 16;
    CHECK(rd::geometry::create(peer, 3, streams, attrs).failed());
    CHECK(rd::geometry::create(d, UINT32_MAX, streams, attrs).failed());
    rd::index_stream index{data, 48, 4, rd::index_format::uint32};
    auto indexed = rd::geometry::create(d, 3, streams, attrs, index).value();
    index.count = 5;
    CHECK(rd::geometry::create(d, 3, streams, attrs, index).failed());
    index.count = 3;
    index.offset = 49;
    CHECK(rd::geometry::create(d, 3, streams, attrs, index).failed());
    rd::primitive parts[] = {{triangles, 0, 3, 0}, {indexed, 1, 3, 1}};
    model = rd::mesh::create(d, parts, 2).value();
    parts[0].first = 1;
    CHECK(rd::mesh::create(d, parts, 2).failed());
    parts[0].first = 0;
    parts[1].count = UINT32_MAX;
    CHECK(rd::mesh::create(d, parts, 2).failed());
    CHECK(rd::mesh::create(d, {}, 2).failed());
  }
  CHECK(d.contains(id));
  CHECK(model.primitives()[0].source.attributes()[1].offset == 12);
  CHECK(model.primitives()[1].source.indices()->count == 4);
  auto copy = model;
  model = {};
  CHECK(d.contains(id));
  copy = {};
  CHECK(!d.contains(id));
  rejected.reset();
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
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

TEST_CASE("底层预算跟随分配寿命，多个提交共享同一资源只计一次", "[lifecycle]") {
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

TEST_CASE("暂存切片按实际使用归还，独立大块与空闲页分别释放", "[lifecycle]") {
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

static_assert(!std::is_copy_constructible_v<upload_batch>);
static_assert(!std::is_copy_constructible_v<mapping_lease>);

TEST_CASE("批量上传限制、纹理边界与部分初始化在提交时复核", "[lifecycle]") {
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
  CHECK(q.submit(patch).issue == submit_issue::uninitialized_read);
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

TEST_CASE("映射独占录制，取消、刷新失败与关闭不发布无效写入", "[lifecycle]") {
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

TEST_CASE("映射交付前释放所有者、交付后丢失设备均可排空", "[lifecycle]") {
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

static_assert(!std::is_copy_constructible_v<frame_context>);
static_assert(!std::is_copy_constructible_v<frame_lease>);

TEST_CASE("两个视图共用一帧，直到最后一份执行安全结束才复用", "[lifecycle]") {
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

TEST_CASE("帧槽和提交容量独立，拒绝重试或放弃未提交命令都保持正确借用", "[lifecycle]") {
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
TEST_CASE("交换链重配失败不恢复旧配置，取消和关闭解除窗口占用", "[lifecycle]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto window = root.create_surface(from_canvas("#stage")).value();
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
TEST_CASE("双窗口共用帧槽，快速窗口呈现后仍需等待慢提交", "[lifecycle]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto a = root.create_surface(from_canvas("#left")).value();
  auto b = root.create_surface(from_canvas("#right")).value();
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
    REQUIRE(encoder.begin_render_pass(image.view()).ok());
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

TEST_CASE("左窗延迟退休时右窗仅重试未完成的操作", "[lifecycle]") {
  for (bool submitted : {false, true}) {
    surface_kind kinds[] = {surface_kind::canvas};
    auto root = create_instance({kinds}).value();
    auto d = open_ready(root);
    auto a = root.create_surface(from_canvas("#left")).value();
    auto b = root.create_surface(from_canvas("#right")).value();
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

TEST_CASE("退休中发现设备丢失应立即传播，其他使用仍须等到安全", "[lifecycle]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto target = root.create_surface(from_canvas("#retire")).value();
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
TEST_CASE("取得资格绑定目标和一次提交，未释放录制阻止退休", "[lifecycle]") {
  surface_kind kinds[] = {surface_kind::canvas};
  auto root = create_instance({kinds}).value();
  auto d = open_ready(root);
  auto a = root.create_surface(from_canvas("#left")).value();
  auto b = root.create_surface(from_canvas("#right")).value();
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
  CHECK(deferred.status == submit_status::rejected_reusable);
  CHECK_FALSE(cmd.empty());
  CHECK(second.try_acquire().error().issue == acquire_issue::not_ready);
  latest->busy = false;
  auto receipt = d.default_queue().submit(cmd);
  REQUIRE(receipt.observer);
  auto point = receipt.observer->point();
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
    second.update = {caors::errc::success, true};
    third.update = {caors::errc::success, false};
    CHECK_FALSE(history.status());
    root.poll();
    REQUIRE(history.status());
    CHECK_FALSE(history.status()->failed());
    CHECK_FALSE(a.reached(history.point()).value());
    CHECK(b.reached(point).value());
    CHECK(second.destroyed == 1);
    CHECK(third.destroyed == 0);
    first.update = {fail ? caors::errc::backend_failure : caors::errc::success, false};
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
  CHECK_FALSE(line.admit(task, cmd).observer);
  CHECK(cmd.has_value());
  CHECK(line.issued == 0);
  input.admission = impl::submission_evidence::accepted;
  auto observed = line.admit(task, cmd).observer;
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
  CHECK_FALSE(line.admit(task, cmd).observer);
  CHECK_FALSE(cmd);
  CHECK(line.issued == 1);
  CHECK(line.poll(false));
  cmd = record(input);
  CHECK_FALSE(line.admit(task, cmd).observer);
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
    REQUIRE(line.admit(task, cmd).observer);
  }
  auto extra = record(input);
  CHECK_FALSE(line.admit(task, extra).observer);
  input.update = {caors::errc::success, true};
  CHECK_FALSE(line.poll(false));
  REQUIRE(line.admit(task, extra).observer);
  CHECK_FALSE(line.poll(false));
  extra = record(input);
  CHECK(line.prefix == UINT64_MAX);
  CHECK_FALSE(line.admit(task, extra).observer);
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
}

namespace {
TEST_CASE("缓冲区校验失败、取消和设备排空不会交付旧资源", "[lifecycle]") {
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
  auto request = gpu.request_texture_view(id);
  root.poll();
  auto view = std::move(*request.try_take()).value();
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
  image.reset();
  view.reset();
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

TEST_CASE("视图在请求时保活纹理，最后一份视图释放才回收", "[lifecycle]") {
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
TEST_CASE("采样器过滤和寻址校验，取消后仍可重试", "[lifecycle]") {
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
TEST_CASE("模块目标不符和损坏指令在调用后端前拒绝", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto wrong = gpu.request_shader_module(shader_code::wgsl("")).try_take();
  REQUIRE(wrong);
  REQUIRE(wrong->failed());
  CHECK(wrong->error().issue == request_issue::wrong_shader_target);
  std::uint32_t words[] = {0x07230203, 0x10600, 0, 4, 0, 0};
  for (auto last : {0u, 0xffff0001u, 0x10011u, 0x10036u, 0x10038u}) {
    words[5] = last;
    auto failed = gpu.request_shader_module(shader_code::validated_spirv(words)).try_take();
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
TEST_CASE("强制布局哈希碰撞仍逐字段、逐组判断等价性", "[lifecycle]") {
  impl::pipeline_cache cache;
  constexpr std::uint64_t collision = 42;
  using K = binding_kind;
  using S = shader_stage;
  auto group = [](binding_layout field) {
    auto record = std::make_shared<impl::resource_record>();
    record->kind = request_stage::bind_group_layout;
    record->bindings = std::make_unique<impl::binding_data>();
    record->bindings->fields.push_back(field);
    record->native = std::make_unique<impl::native_resource>();
    return record;
  };
  auto pipeline = [](std::initializer_list<impl::retained> groups) {
    auto record = std::make_shared<impl::resource_record>();
    record->kind = request_stage::pipeline_layout;
    record->bindings = std::make_unique<impl::binding_data>();
    record->bindings->dependencies = groups;
    record->native = std::make_unique<impl::native_resource>();
    return record;
  };
  binding_layout base{0, K::uniform_buffer, S::vertex, 16};
  auto first = group(base);
  REQUIRE_FALSE(cache.reuse_or_track(collision, first));
  binding_layout variants[] = {{1, K::uniform_buffer, S::vertex, 16},
                               {0, K::read_only_storage, S::vertex, 16},
                               {0, K::uniform_buffer, S::fragment, 16},
                               {0, K::uniform_buffer, S::vertex, 32},
                               {0, K::uniform_buffer, S::vertex, 16, true}};
  for (auto field : variants) {
    auto changed = group(field);
    REQUIRE_FALSE(cache.reuse_or_track(collision, changed));
    auto copy = group(field);
    REQUIRE(cache.reuse_or_track(collision, copy));
    CHECK(copy == changed);
  }
  auto second = group(variants[0]);
  auto pair = pipeline({first, second});
  auto reversed = pipeline({second, first});
  auto single = pipeline({first});
  auto equal = pipeline({group(base), group(variants[0])});
  CHECK(impl::layout_hash(*pair) == impl::layout_hash(*equal));
  CHECK_FALSE(cache.reuse_or_track(collision, pair));
  CHECK_FALSE(cache.reuse_or_track(collision, reversed));
  CHECK_FALSE(cache.reuse_or_track(collision, single));
  CHECK(cache.reuse_or_track(collision, equal));
  CHECK(equal == pair);
  auto empty = group(base);
  empty->bindings->fields.clear();
  auto no_groups = pipeline({});
  CHECK_FALSE(cache.reuse_or_track(collision, empty));
  CHECK_FALSE(cache.reuse_or_track(collision, no_groups));
  auto graphics = [&](depth_state state) {
    auto g = pipeline({no_groups});
    g->kind = request_stage::graphics_pipeline;
    g->bindings->pipeline = std::make_unique<impl::pipeline_state>();
    g->bindings->pipeline->depth = state;
    return g;
  };
  auto color_only = graphics({});
  auto opaque = graphics({compare_mode::less, true});
  auto read_only = graphics({compare_mode::less, false});
  auto reverse = graphics({compare_mode::greater, true});
  auto same = graphics({compare_mode::less, true});
  auto alpha = graphics({compare_mode::less, false});
  auto premult = graphics({compare_mode::less, false});
  alpha->bindings->pipeline->blend = blend_mode::source_over;
  premult->bindings->pipeline->blend = blend_mode::premultiplied_over;
  for (auto* g : {&color_only, &opaque, &read_only, &reverse, &alpha, &premult})
    CHECK_FALSE(cache.reuse_or_track(collision, *g));
  REQUIRE(cache.reuse_or_track(collision, same));
  CHECK(same == opaque);
  // 跨越多轮清理，已释放的记录不应被缓存保活，存活的碰撞项仍能命中。
  for (unsigned i = 0; i < 160; ++i) {
    auto temporary = group({i, K::sampler, S::fragment});
    std::weak_ptr<impl::resource_record> weak = temporary;
    REQUIRE_FALSE(cache.reuse_or_track(impl::layout_hash(*temporary), temporary));
    temporary.reset();
    CHECK(weak.expired());
  }
  auto again = pipeline({first, second});
  REQUIRE(cache.reuse_or_track(collision, again));
  CHECK(again == pair);
}

TEST_CASE("计算 Storage 运行时数组要求独占绑定和完整元素", "[lifecycle]") {
  shader_binding bindings[] = {{0, 0, binding_kind::storage_buffer, shader_stage::compute, 32}};
  shader_member fields[] = {{"data", 0, 0, 0, 16, 16, 16, 0}, {"extra", 0, 0, 16, 4, 4}};
  reflected_entry entries[] = {{"main", shader_stage::compute, bindings, fields}};
  CHECK(shader_reflection::create(entries).failed());
  entries[0].members = std::span(fields).first(1);
  CHECK(shader_reflection::create(entries).ok());
  fields[0].stride = 0;
  CHECK(shader_reflection::create(entries).failed());
  fields[0].stride = 16;
  bindings[0].min_size = 8;
  CHECK(shader_reflection::create(entries).failed());
  bindings[0].min_size = 16;
  bindings[0].kind = binding_kind::uniform_buffer;
  CHECK(shader_reflection::create(entries).failed());
}

TEST_CASE("离线反射与制品深复制输入，错误候选不影响当前版本", "[lifecycle]") {
  using enum shader_stage;
  shader_library active;
  {
    std::string name = "scale", field = "dest", entry = "main";
    shader_binding bindings[] = {{0, 0, binding_kind::storage_buffer, compute, 16}};
    shader_member members[] = {{field, 0, 0, 0, 4, 4, 4, 4}};
    reflected_entry entries[] = {{entry, compute, bindings, members}, {"second", vertex}};
    auto reflection = shader_reflection::create(entries).value();
    auto words = std::to_array(comp_words);
    std::string text = "@compute @workgroup_size(1) fn main() {}";
    shader_artifact artifacts[] = {{name, shader_code::validated_spirv(words), reflection},
                                   {name, shader_code::wgsl(text), reflection}};
    active = shader_library::load(artifacts).value();
    artifacts[1].code = artifacts[0].code;
    CHECK(shader_library::load(artifacts).failed());
    artifacts[1].code = shader_code::wgsl({});
    CHECK(shader_library::load(artifacts).failed());
    words[0] = 0;
    text[0] = 'X';
    CHECK(shader_library::load(std::span(artifacts).first(1)).failed());
    members[0].count = UINT64_MAX;
    CHECK(shader_reflection::create(entries).failed());
    members[0].count = 4;
    members[0].stride = 2;
    CHECK(shader_reflection::create(entries).failed());
    members[0].stride = 4;
    members[0].alignment = 3;
    CHECK(shader_reflection::create(entries).failed());
    members[0].alignment = 4;
    members[0].binding = 1;
    CHECK(shader_reflection::create(entries).failed());
    members[0].binding = 0;
    entries[1] = entries[0];
    CHECK(shader_reflection::create(entries).failed());
    name[0] = field[0] = entry[0] = 'X';
    bindings[0].min_size = 8;
  }
  REQUIRE_FALSE(active.find("missing", shader_format::wgsl));
  auto* wgsl = active.find("scale", shader_format::wgsl);
  auto* spirv = active.find("scale", shader_format::spirv);
  REQUIRE(wgsl);
  REQUIRE(spirv);
  CHECK(*static_cast<const char*>(wgsl->code.data()) == '@');
  CHECK(*static_cast<const std::uint32_t*>(spirv->code.data()) == comp_words[0]);
  auto saved = spirv->reflection;
  active = {};
  CHECK(saved.entries().size() == 2);
  CHECK_FALSE(saved.find("main", vertex));
  auto* info = saved.find("main", compute);
  REQUIRE(info);
  CHECK(info->members.front().name == "dest");
  CHECK(info->bindings.front().min_size == 16);
}

TEST_CASE("同设备合并模块请求，跨设备隔离且候选失败可重试", "[lifecycle]") {
  // 同一逻辑名称的两个片元制品，分别代表依赖更新前后的库快照。
  // 模拟设备固定接收 SPIR-V，不能按宿主平台选择 WGSL。
  auto load = [](auto& words, auto& entries) {
    shader_artifact artifact{"surface", shader_code::validated_spirv(words),
                             shader_reflection::create(entries).value()};
    return shader_library::load({&artifact, 1}).value();
  };
  auto active = load(portable::mask_color_words, portable::mask_color_entries);
  auto candidate = load(portable::mask_shadow_words, portable::mask_shadow_entries);
  auto lookup = [](const shader_library& lib) {
    auto* artifact = lib.find("surface", target_shader_format());
    REQUIRE(artifact);
    return artifact->code;
  };
  auto root = create_instance().value();
  auto first = open_ready(root);
  auto second = open_ready(root);
  auto count = impl::module_creations;
  auto code = lookup(active);
  auto abandoned = first.request_shader_module(code);
  auto* callback = impl::last_module;
  callback->pending = 1;
  abandoned.cancel();
  auto keep = first.request_shader_module(code);
  auto peer = second.request_shader_module(code);
  REQUIRE(impl::module_creations == count + 2);
  root.poll();
  CHECK_FALSE(keep.try_take());
  auto other = std::move(*peer.try_take()).value();
  CHECK_FALSE(first.contains(other.ref()));
  callback->pending = 0;
  root.poll();
  auto current = std::move(*keep.try_take()).value();
  auto replacement = lookup(candidate);
  auto failed = first.request_shader_module(replacement);
  impl::last_module->code = caors::errc::backend_failure;
  root.poll();
  REQUIRE(failed.try_take()->failed());
  auto hit = first.request_shader_module(lookup(active));
  auto peer_hit = second.request_shader_module(lookup(active));
  auto retry = first.request_shader_module(replacement);
  REQUIRE(impl::module_creations == count + 4);
  root.poll();
  auto alias = std::move(*hit.try_take()).value();
  REQUIRE(alias.ref() != current.ref());
  alias.reset();
  CHECK(first.contains(current.ref()));
  REQUIRE(peer_hit.try_take()->ok());
  auto updated = std::move(*retry.try_take()).value();
  CHECK(first.contains(updated.ref()));
  CHECK_FALSE(second.contains(updated.ref()));
  CHECK(second.contains(other.ref()));
  // 第一个设备已完成重试，第二个仍可独立创建同一份新代码。
  auto peer_update = second.request_shader_module(lookup(candidate));
  REQUIRE(impl::module_creations == count + 5);
  root.poll();
  REQUIRE(peer_update.try_take()->ok());
  CHECK(first.contains(current.ref()));
  CHECK(second.contains(other.ref()));
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("预热按项限额，普通请求和驻留命中共享同一次后端创建", "[lifecycle]") {
  auto root = create_instance().value();
  auto opening = root.request_device({.warmup_capacity = 1});
  latest->ready = latest->quiet = true;
  root.poll();
  auto gpu = std::move(*opening.try_take()).value();
  auto layout_request = gpu.request_pipeline_layout({});
  auto module_request = gpu.request_shader_module(shader_code::validated_spirv(comp_words));
  root.poll();
  auto layout = std::move(*layout_request.try_take()).value();
  auto module = std::move(*module_request.try_take()).value();
  auto warm = [&] {
    return gpu.request_compute_pipeline(layout.ref(), {module.ref(), "main"}, pipeline_use::warmup);
  };
  auto count = impl::pipeline_creations;
  auto discarded = warm();
  auto* callback = impl::last_pipeline;
  callback->pending = 1;
  discarded.cancel();
  REQUIRE(discarded.try_take()->failed());
  root.poll();
  auto full = warm().try_take();
  REQUIRE(full);
  REQUIRE(full->failed());
  CHECK(full->error().issue == request_issue::warmup_full);
  auto normal = gpu.request_compute_pipeline(layout.ref(), {module.ref(), "main"});
  REQUIRE(impl::pipeline_creations == count + 1);
  callback->pending = 0;
  root.poll();
  auto owner = std::move(*normal.try_take()).value();
  auto hit = warm();
  root.poll();
  REQUIRE(warm().try_take()->error().issue == request_issue::warmup_full);
  auto resident = std::move(*hit.try_take()).value();
  owner.reset();
  auto again = warm();
  REQUIRE(impl::pipeline_creations == count + 1);
  root.poll();
  REQUIRE(again.try_take()->ok());
  resident.reset();
  auto failed = warm();
  REQUIRE(impl::pipeline_creations == count + 2);
  impl::last_pipeline->code = caors::errc::backend_failure;
  root.poll();
  REQUIRE(failed.try_take()->failed());
  auto retry = warm();
  REQUIRE(impl::pipeline_creations == count + 3);
  root.poll();
  REQUIRE(retry.try_take()->ok());
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("管线索引碰撞仍需比较模块原文与固定状态", "[lifecycle]") {
  impl::pipeline_cache cache;
  auto layout = std::make_shared<impl::resource_record>();
  auto make = [&](std::string_view text) {
    auto module = std::make_shared<impl::resource_record>();
    module->source = std::make_unique<impl::module_source>(shader_code::wgsl(text));
    module->source->hash = 7;
    auto p = std::make_shared<impl::resource_record>();
    p->kind = request_stage::compute_pipeline;
    p->native = std::make_unique<impl::native_resource>();
    p->bindings = std::make_unique<impl::binding_data>();
    p->bindings->pipeline = std::make_unique<impl::pipeline_state>();
    p->bindings->pipeline->entry = "main";
    p->bindings->dependencies = {layout, module};
    return p;
  };
  auto a = make("A");
  auto b = make("B");
  auto changed = make("A");
  changed->bindings->pipeline->entry = "other";
  auto same = make("A");
  CHECK_FALSE(cache.reuse_or_track(42, a));
  CHECK_FALSE(cache.reuse_or_track(42, b));
  CHECK_FALSE(cache.reuse_or_track(42, changed));
  CHECK(cache.reuse_or_track(42, same));
  CHECK(a == same);
}

TEST_CASE("图形输入按组检查设备、失效身份与组数上限，失败后仍可录制", "[lifecycle]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    auto resolve = [&](auto r) {
      root.poll();
      auto v = r.try_take();
      REQUIRE(v);
      REQUIRE(v->ok());
      return std::move(*v).value();
    };
    auto make = [&](device& owner) {
      auto layout = resolve(owner.request_bind_group_layout({}));
      return resolve(owner.request_bind_group(layout.ref(), {}));
    };
    auto a = make(d);
    auto b = make(d);
    auto other = make(peer);
    auto image = resolve(d.request_texture(
        {8, 8, 1, 1, texture_format::depth32_float, texture_usage::render_attachment}));
    auto z = resolve(d.request_texture_view(image.ref()));
    auto e = d.create_command_encoder().value();
    bind_group_ref inputs[]{a.ref(), other.ref()};
    CHECK(e.begin_depth_pass({z.ref()}, inputs).failed());
    inputs[1] = b.ref();
    b.reset();
    CHECK(e.begin_depth_pass({z.ref()}, inputs).failed());
    REQUIRE(d.pipeline_limits().max_bind_groups == 4);
    bind_group_ref many[]{a.ref(), a.ref(), a.ref(), a.ref(), a.ref()};
    CHECK(e.begin_depth_pass({z.ref()}, many).failed());
    REQUIRE(e.begin_depth_pass({z.ref()}, std::span<const bind_group_ref>(many, 4)).ok());
    a.reset();
    REQUIRE(e.end_pass().ok());
    REQUIRE(std::move(e).finish().ok());
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("图形特化按阶段、编号和值合并在途请求", "[lifecycle]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto resolve = [&](auto request) {
      root.poll();
      auto result = request.try_take();
      REQUIRE(result);
      REQUIRE(result->ok());
      return std::move(*result).value();
    };
    auto layout = resolve(d.request_pipeline_layout({}));
    auto vs = resolve(d.request_shader_module(shader_code::validated_spirv(vert_words)));
    auto fs = resolve(d.request_shader_module(shader_code::validated_spirv(frag_words)));
    graphics_pipeline_desc desc{layout.ref(), {vs.ref(), "main"}, {fs.ref(), "main"}};
    pipeline_constant values[] = {{7, 4}, {0, -1}};
    desc.specialization.fragment = values;
    auto count = impl::pipeline_creations;
    auto first = d.request_graphics_pipeline(desc);
    auto* pending = impl::last_pipeline;
    pending->pending = 1;
    std::swap(values[0], values[1]);
    auto same = d.request_graphics_pipeline(desc);
    REQUIRE(impl::pipeline_creations == count + 1);
    values[1].value = 8;
    auto changed = d.request_graphics_pipeline(desc);
    REQUIRE(impl::pipeline_creations == count + 2);
    desc.specialization = {values, {}};
    auto vertex = d.request_graphics_pipeline(desc);
    REQUIRE(impl::pipeline_creations == count + 3);
    for (auto invalid : {0u, 65536u}) {
      values[1].id = invalid;
      auto rejected = d.request_graphics_pipeline(desc).try_take();
      REQUIRE(rejected);
      REQUIRE(rejected->failed());
    }
    CHECK(impl::pipeline_creations == count + 3);
    pending->pending = 0;
    auto a = resolve(std::move(first));
    auto b = resolve(std::move(same));
    auto c = resolve(std::move(changed));
    auto v = resolve(std::move(vertex));
    values[1] = {7, 4};
    desc.specialization = {{}, values};
    auto reused = resolve(d.request_graphics_pipeline(desc));
    CHECK(impl::pipeline_creations == count + 3);
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("顶点输入按真实范围验证布局、初始化、跨设备与退休", "[lifecycle]") {
  auto root = create_instance().value();
  {
    auto d = open_ready(root);
    auto peer = open_ready(root);
    auto resolve = [&](auto r) {
      root.poll();
      auto v = r.try_take();
      REQUIRE(v);
      REQUIRE(v->ok());
      return std::move(*v).value();
    };
    auto layout = resolve(d.request_pipeline_layout({}));
    auto vertex = resolve(d.request_shader_module(shader_code::validated_spirv(vert_words)));
    auto fragment = resolve(d.request_shader_module(shader_code::validated_spirv(frag_words)));
    vertex_stream_layout streams[] = {{12, false}, {16, true}};
    vertex_attribute attrs[] = {{0, 0, 0, vertex_format::float3}, {1, 1, 0, vertex_format::float4}};
    graphics_pipeline_desc desc{layout.ref(), {vertex.ref(), "main"}, {fragment.ref(), "main"}};
    desc.vertices = {streams, attrs};
    auto count = impl::pipeline_creations;
    auto pipeline = resolve(d.request_graphics_pipeline(desc));
    std::swap(attrs[0], attrs[1]);
    auto same = resolve(d.request_graphics_pipeline(desc));
    REQUIRE(impl::pipeline_creations == count + 1);
    streams[1].per_instance = false;
    auto different = resolve(d.request_graphics_pipeline(desc));
    REQUIRE(impl::pipeline_creations == count + 2);
    auto reject = [&] {
      auto r = d.request_graphics_pipeline(desc);
      root.poll();
      REQUIRE(r.try_take()->failed());
    };
    desc.color = texture_format::none;
    reject();
    desc.depth = {compare_mode::less, true};
    desc.blend = blend_mode::source_over;
    reject();
    desc.blend = blend_mode::replace;
    auto depth_pipeline = resolve(d.request_graphics_pipeline(desc));
    desc.color = texture_format::rgba8_unorm;
    auto color_depth = resolve(d.request_graphics_pipeline(desc));
    CHECK(depth_pipeline.ref() != color_depth.ref());
    desc.depth = {};
    attrs[0].location = 0;
    reject();
    attrs[0].location = 1;
    attrs[0].offset = 4;
    reject();
    attrs[0].offset = 0;
    streams[1].stride = 2049;
    reject();
    auto image = resolve(d.request_texture({4, 4, 1, 1, {}, texture_usage::render_attachment}));
    auto target = resolve(d.request_texture_view(image.ref(), {}));
    auto usage = buffer_usage::copy_dst | buffer_usage::vertex | buffer_usage::index;
    auto data = resolve(d.request_buffer({76, usage}));
    auto foreign = resolve(peer.request_buffer({76, usage}));
    auto e = d.create_command_encoder().value();
    auto* pending = impl::latest_commands;
    REQUIRE(e.begin_render_pass(target.ref()).ok());
    vertex_source buffers[] = {{data.ref(), 0}, {data.ref(), 36}};
    geometry_input input{buffers, index_source{data.ref(), 68, index_format::uint16}, 3, 1, 3, 2};
    CHECK(e.draw(pipeline.ref(), 3).failed());
    buffers[0].buffer = foreign.ref();
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    buffers[0].buffer = data.ref();
    input.indices->offset = 69;
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.indices->offset = 68;
    input.instances = 3;
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.instances = 2;
    input.first = UINT32_MAX;
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.first = 1;
    input.clip = scissor_rect{0, 0, 0, 4};
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.clip = scissor_rect{3, 0, UINT32_MAX, 4};
    CHECK(e.draw_geometry(pipeline.ref(), input).failed());
    input.clip = scissor_rect{1, 2, 3, 2};
    REQUIRE(e.draw_geometry(pipeline.ref(), input).ok());
    input.clip.reset();
    REQUIRE(e.draw_geometry(pipeline.ref(), input).ok());
    REQUIRE(e.end_pass().ok());
    auto command = std::move(e).finish().value();
    auto q = d.default_queue();
    CHECK(q.submit(command).issue == submit_issue::uninitialized_read);
    auto clear = [&](std::uint64_t offset, std::uint64_t size) {
      auto clear_encoder = d.create_command_encoder().value();
      REQUIRE(clear_encoder.clear_buffer(data.ref(), offset, size).ok());
      auto work = std::move(clear_encoder).finish().value();
      REQUIRE(q.submit(work).observer);
      impl::latest_commands->safe = true;
      root.poll();
    };
    clear(0, 68);
    CHECK(q.submit(command).issue == submit_issue::uninitialized_read);
    clear(68, 8);
    data.reset();
    pipeline.reset();
    REQUIRE(q.submit(command).observer);
    pending->safe = true;
    root.poll();
  }
  root.request_close();
  for (int i = 0; i < 8; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}
TEST_CASE("双视图共享图形创建，撤回等待与异格式延迟互不影响", "[lifecycle]") {
  auto root = create_instance().value();
  auto d = open_ready(root);
  auto resolve = [&](auto request) {
    root.poll();
    auto result = request.try_take();
    REQUIRE(result);
    REQUIRE(result->ok());
    return std::move(*result).value();
  };
  auto layout = resolve(d.request_pipeline_layout({}));
  auto vertex = resolve(d.request_shader_module(shader_code::validated_spirv(vert_words)));
  auto fragment = resolve(d.request_shader_module(shader_code::validated_spirv(frag_words)));
  graphics_pipeline_desc desc{layout.ref(), {vertex.ref(), "main"}, {fragment.ref(), "main"}};
  const auto count = impl::pipeline_creations;
  auto game = d.request_graphics_pipeline(desc);
  auto* shared = impl::last_pipeline;
  shared->pending = 1;
  auto debug = d.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 1);
  debug.cancel();
  // 单采样基线下，非法组合必须在查找共享对象之前拒绝。
  desc.samples = 4;
  auto rejected = d.request_graphics_pipeline(desc).try_take();
  REQUIRE(rejected);
  REQUIRE(rejected->failed());
  CHECK(rejected->error().reason.code() == caors::make_error_code(caors::errc::unsupported));
  CHECK(impl::pipeline_creations == count + 1);
  desc.samples = 1;
  desc.color = texture_format::bgra8_unorm;
  auto preview = d.request_graphics_pipeline(desc);
  auto* delayed = impl::last_pipeline;
  REQUIRE(delayed != shared);
  delayed->pending = 1;
  for (unsigned i = 0; i < 3; ++i) {
    root.poll();
    CHECK_FALSE(game.try_take());
    CHECK_FALSE(preview.try_take());
    CHECK(impl::pipeline_creations == count + 2);
  }
  shared->pending = 0;
  root.poll();
  auto ready = game.try_take();
  REQUIRE(ready);
  REQUIRE(ready->ok());
  CHECK_FALSE(preview.try_take());
  delayed->pending = 0;
  root.poll();
  auto other = preview.try_take();
  REQUIRE(other);
  REQUIRE(other->ok());
  CHECK(d.contains(ready->value().ref()));
  CHECK(impl::pipeline_creations == count + 2);
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("管线按代码与入口合并，观察者独立取消、交付和重试", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  auto layout_request = gpu.request_pipeline_layout({});
  auto other_layout = peer.request_pipeline_layout({});
  auto code = shader_code::validated_spirv(comp_words);
  auto module_request = gpu.request_shader_module(code);
  auto copy_request = gpu.request_shader_module(code);
  auto other_module = peer.request_shader_module(code);
  auto vertex_request = gpu.request_shader_module(shader_code::validated_spirv(vert_words));
  auto fragment_request = gpu.request_shader_module(shader_code::validated_spirv(frag_words));
  root.poll();
  auto take = [](auto& request) { return std::move(*request.try_take()).value(); };
  auto layout = take(layout_request);
  auto module = take(module_request);
  auto copy = take(copy_request);
  auto vertex = take(vertex_request);
  auto fragment = take(fragment_request);
  auto count = impl::pipeline_creations;
  auto request = [&](std::string_view name) {
    return gpu.request_compute_pipeline(layout.ref(), {module.ref(), name});
  };
  std::string name = "main";
  auto cancel = request(name);
  name[0] = 'X';
  auto* pending = impl::last_pipeline;
  pending->pending = 1;
  cancel.cancel();
  root.poll();
  auto first = request("main");
  auto second = gpu.request_compute_pipeline(layout.ref(), {copy.ref(), "main"});
  CHECK_FALSE(first.try_take());
  REQUIRE(impl::pipeline_creations == count + 1);
  auto foreign_layout = take(other_layout);
  auto foreign_module = take(other_module);
  auto foreign =
      peer.request_compute_pipeline(foreign_layout.ref(), {foreign_module.ref(), "main"});
  REQUIRE(impl::pipeline_creations == count + 2);
  pending->pending = 0;
  root.poll();
  auto a = take(first);
  auto b = take(second);
  CHECK(a.ref() != b.ref());
  a.reset();
  CHECK(gpu.contains(b.ref()));
  auto hit = request("main");
  REQUIRE(impl::pipeline_creations == count + 2);
  auto fail = request("missing");
  auto again = request("missing");
  REQUIRE(impl::pipeline_creations == count + 3);
  impl::last_pipeline->code = caors::errc::backend_failure;
  auto retry = request("missing");
  REQUIRE(impl::pipeline_creations == count + 4);
  root.poll();
  CHECK(hit.try_take()->ok());
  CHECK(foreign.try_take()->ok());
  CHECK(fail.try_take()->failed());
  CHECK(again.try_take()->failed());
  CHECK(retry.try_take()->ok());
  b.reset();
  auto recreated = request("main");
  REQUIRE(impl::pipeline_creations == count + 5);

  graphics_pipeline_desc desc{layout.ref(), {vertex.ref(), "main"}, {fragment.ref(), "main"}};
  auto draw = gpu.request_graphics_pipeline(desc);
  auto shared = gpu.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 6);
  desc.fragment.name = "alternate";
  auto different = gpu.request_graphics_pipeline(desc);
  desc.fragment.module = vertex.ref();
  auto changed = gpu.request_graphics_pipeline(desc);
  desc.color = texture_format::bgra8_unorm;
  auto closing = gpu.request_graphics_pipeline(desc);
  auto waiting = gpu.request_graphics_pipeline(desc);
  REQUIRE(impl::pipeline_creations == count + 9);
  auto* callback = impl::last_pipeline;
  callback->pending = 1;
  layout.reset();
  vertex.reset();
  fragment.reset();
  root.poll();
  CHECK(recreated.try_take()->ok());
  CHECK(draw.try_take()->ok());
  CHECK(shared.try_take()->ok());
  CHECK(different.try_take()->ok());
  CHECK(changed.try_take()->ok());
  root.request_close();
  root.poll();
  CHECK_FALSE(root.close_status().drained());
  CHECK(closing.try_take()->failed());
  CHECK(waiting.try_take()->failed());
  callback->pending = 0;
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("布局共享在途创建，取消只影响当前请求，失败或释放后可重新创建", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  binding_layout fields[] = {{0, binding_kind::uniform_buffer, shader_stage::vertex, 16}};
  auto count = impl::binding_creations;
  auto cancelled = gpu.request_bind_group_layout(fields);
  auto* pending = impl::last_binding;
  pending->pending = 1;
  auto keep = gpu.request_bind_group_layout(fields);
  REQUIRE(impl::binding_creations == count + 1);
  cancelled.cancel();
  root.poll();
  CHECK_FALSE(keep.try_take());
  pending->pending = 0;
  root.poll();
  auto owner = std::move(*keep.try_take()).value();
  auto stale = owner.ref();
  owner.reset();
  CHECK_FALSE(gpu.contains(stale));
  auto failed = gpu.request_bind_group_layout(fields);
  REQUIRE(impl::binding_creations == count + 2);
  impl::last_binding->code = caors::errc::backend_failure;
  auto retry = gpu.request_bind_group_layout(fields);
  REQUIRE(impl::binding_creations == count + 3);
  root.poll();
  CHECK(failed.try_take()->failed());
  auto fresh = std::move(*retry.try_take()).value();
  CHECK(fresh.ref() != stale);
  CHECK(gpu.contains(fresh.ref()));
  root.request_close();
  for (int i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("布局按完整内容复用，公开身份独立，组号按输入顺序验证", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  using K = binding_kind;
  using S = shader_stage;
  binding_layout fields[] = {{4, K::sampler, S::fragment},
                             {1, K::uniform_buffer, S::vertex, 64, true}};
  auto count = impl::binding_creations;
  auto a = gpu.request_bind_group_layout(fields);
  std::swap(fields[0], fields[1]);
  auto b = gpu.request_bind_group_layout(fields);
  auto c = peer.request_bind_group_layout(fields);
  CHECK(impl::binding_creations == count + 2);
  fields[0].dynamic = false;
  auto changed = gpu.request_bind_group_layout(fields);
  CHECK(impl::binding_creations == count + 3);
  fields[0].visibility = {};
  CHECK(gpu.request_bind_group_layout(fields).try_take()->failed());
  fields[0] = {1, K::storage_buffer, S::vertex};
  CHECK(gpu.request_bind_group_layout(fields).try_take()->failed());
  fields[0] = {1, K::texture_2d, S::fragment, 0, true};
  CHECK(gpu.request_bind_group_layout(fields).try_take()->failed());
  root.poll();
  auto first = std::move(*a.try_take()).value();
  auto second = std::move(*b.try_take()).value();
  auto foreign = std::move(*c.try_take()).value();
  auto plain = std::move(*changed.try_take()).value();
  resource_info aliases[2];
  REQUIRE(gpu.inspect(first.ref(), std::span(aliases).first(1)).value().written == 1);
  REQUIRE(gpu.inspect(second.ref(), std::span(aliases).last(1)).value().written == 1);
  CHECK(aliases[0].id == aliases[1].id);
  CHECK(aliases[0].public_ids == 2);
  CHECK(first.ref() != second.ref());
  first.reset();
  CHECK(gpu.contains(second.ref()));
  bind_group_layout_ref layouts[] = {second.ref(), plain.ref()};
  shader_binding req[] = {{0, 1, K::uniform_buffer, S::vertex, 64}};
  auto good = gpu.request_pipeline_layout(layouts, req);
  auto equivalent = gpu.request_pipeline_layout(layouts);
  CHECK(impl::binding_creations == count + 4);
  std::swap(layouts[0], layouts[1]);
  auto reversed = gpu.request_pipeline_layout(layouts);
  CHECK(impl::binding_creations == count + 5);
  std::swap(layouts[0], layouts[1]);
  req[0].min_size = 128;
  CHECK(gpu.request_pipeline_layout(layouts, req).try_take()->failed());
  req[0].min_size = 64;
  req[0].visibility = S::fragment;
  CHECK(gpu.request_pipeline_layout(layouts, req).try_take()->failed());
  layouts[1] = foreign.ref();
  CHECK(gpu.request_pipeline_layout(layouts).try_take()->failed());
  bind_group_layout_ref too_many[5]{};
  auto rejected = gpu.request_pipeline_layout(too_many).try_take();
  REQUIRE(rejected);
  CHECK(rejected->error().reason.code() == caors::make_error_code(caors::errc::unsupported));
  root.poll();
  auto layout = std::move(*good.try_take()).value();
  auto sibling = std::move(*equivalent.try_take()).value();
  CHECK(reversed.try_take()->ok());
  auto stale = layout.ref();
  CHECK(stale != sibling.ref());
  layout.reset();
  CHECK_FALSE(gpu.contains(stale));
  CHECK(gpu.contains(sibling.ref()));
  root.request_close();
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("绑定范围、用途和类型在取得保活时校验，绑定组独立持有视图", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto peer = open_ready(root);
  binding_layout fields[] = {{0, binding_kind::uniform_buffer, shader_stage::vertex, 16},
                             {1, binding_kind::texture_2d, shader_stage::fragment}};
  auto layout_request = gpu.request_bind_group_layout(fields);
  auto buffer_request_a = gpu.request_buffer({512, buffer_usage::uniform});
  auto buffer_request_b = gpu.request_buffer({512, buffer_usage::copy_src});
  auto other = peer.request_buffer({512, buffer_usage::uniform});
  texture_desc d{};
  d.width = d.height = 8;
  d.usage = texture_usage::sampled;
  auto image_request = gpu.request_texture(d);
  root.poll();
  auto image = std::move(*image_request.try_take()).value();
  auto pending = gpu.request_texture_view(image.ref());
  image.reset();
  root.poll();
  auto view = std::move(*pending.try_take()).value();
  auto layout = std::move(*layout_request.try_take()).value();
  auto uniform = std::move(*buffer_request_a.try_take()).value();
  auto wrong = std::move(*buffer_request_b.try_take()).value();
  auto foreign = std::move(*other.try_take()).value();
  auto fails = [&](binding entry) {
    binding entries[] = {entry, {1, view.ref()}};
    auto rejected = gpu.request_bind_group(layout.ref(), entries).try_take();
    REQUIRE(rejected);
    CHECK(rejected->failed());
  };
  fails({0, foreign.ref(), 0, 16});
  fails({0, wrong.ref(), 0, 16});
  fails({0, uniform.ref(), 1, 16});
  fails({0, uniform.ref(), 256, UINT64_MAX});
  fails({0, uniform.ref(), 0, 8});
  fails({0, view.ref()});
  fails({1, view.ref()});
  binding entries[] = {{1, view.ref()}, {0, uniform.ref(), 256, 256}};
  auto group_request = gpu.request_bind_group(layout.ref(), entries);
  view.reset();
  uniform.reset();
  layout.reset();
  root.poll();
  auto group = std::move(*group_request.try_take()).value();
  CHECK(impl::textures == 1);
  resource_info path[5]{};
  auto tree = gpu.inspect(group.ref(), path).value();
  REQUIRE(tree.written == 5);
  CHECK_FALSE(tree.truncated);
  CHECK(path[0].kind == request_stage::bind_group);
  CHECK(path[1].kind == request_stage::bind_group_layout);
  CHECK(path[2].kind == request_stage::buffer);
  CHECK(path[3].kind == request_stage::texture_view);
  CHECK(path[4].kind == request_stage::texture);
  for (std::size_t i = 1; i < 5; ++i) {
    CHECK(path[i].retained_by == (i == 4 ? 3u : 0u));
    CHECK(path[i].public_ids == 0);
  }
  group.reset();
  CHECK(impl::textures == 0);
  root.request_close();
  root.poll();
  root.poll();
  CHECK(root.close_status().drained());
}
}

namespace {
static_assert(!std::is_copy_constructible_v<command_encoder>);
static_assert(!std::is_copy_constructible_v<command_buffer>);
TEST_CASE("流式接纳有界，普通提交可用且容量一能轮转", "[lifecycle]") {
  for (unsigned capacity : {1u, 2u, 4u}) {
    CAPTURE(capacity);
    auto root = create_instance().value();
    auto opening = root.request_device({.submission_capacity = capacity});
    latest->ready = latest->quiet = true;
    root.poll();
    auto gpu = std::move(*opening.try_take()).value();
    auto q = gpu.default_queue();
    auto request = gpu.request_buffer({16, buffer_usage::copy_dst | buffer_usage::copy_src});
    root.poll();
    auto target = std::move(*request.try_take()).value();
    auto make = [&](unsigned kind) {
      auto encoder = gpu.create_command_encoder().value();
      impl::latest_commands->safe = true;
      std::array<std::byte, 16> bytes{};
      if (kind == 0)
        REQUIRE(encoder.upload_buffer(target.ref(), 0, bytes).ok());
      else if (kind == 1)
        REQUIRE(encoder.read_buffer(target.ref(), 0, 16).ok());
      else
        REQUIRE(encoder.clear_buffer(target.ref(), 0, 16).ok());
      return std::move(encoder).finish().value();
    };
    for (unsigned round = 0; round < 32; ++round) {
      auto start = latest->submits;
      auto limit = capacity == 1 ? 1u : capacity - 1;
      impl::simulated_commands* delayed = nullptr;
      for (unsigned i = 0; i < limit; ++i) {
        auto cmd = make(i % 2);
        if (limit > 1 && i == 0) {
          delayed = impl::latest_commands;
          delayed->safe = false;
        }
        REQUIRE(q.submit(cmd).status == submit_status::accepted);
      }
      // 后续载荷已退休，等待前缀的记录仍应计入流式配额。
      if (delayed)
        root.poll();
      auto blocked = make(1);
      auto full = q.submit(blocked);
      REQUIRE(full.status == submit_status::rejected_reusable);
      CHECK(full.issue == submit_issue::capacity);
      CHECK(full.reason.code() == caors::make_error_code(caors::errc::pending));
      CHECK_FALSE(blocked.empty());
      CHECK(latest->submits == start + limit);
      auto ordinary = make(2);
      if (capacity == 1) {
        REQUIRE(q.submit(ordinary).issue == submit_issue::capacity);
        root.poll();
      }
      REQUIRE(q.submit(ordinary).status == submit_status::accepted);
      if (delayed)
        delayed->safe = true;
      root.poll();
      REQUIRE(q.submit(blocked).status == submit_status::accepted);
      CHECK(latest->submits == start + limit + 2);
      root.poll();
    }
    target.reset();
    root.request_close();
    for (unsigned i = 0; i < 6; ++i)
      root.poll();
    CHECK(root.close_status().drained());
  }
}

TEST_CASE("提交容量耗尽后保留命令并可在推进后重试", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto q = gpu.default_queue();
  auto pending = gpu.request_buffer({256, buffer_usage::copy_dst});
  root.poll();
  auto target = std::move(*pending.try_take()).value();
  auto open = [&] {
    auto encoder = gpu.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(target.ref(), 0, 256).ok());
    return std::move(encoder).finish().value();
  };
  for (unsigned i = 0; i < 32; ++i) {
    auto cmd = open();
    impl::latest_commands->safe = true;
    REQUIRE(q.submit(cmd).status == submit_status::accepted);
  }
  auto cmd = open();
  impl::latest_commands->safe = true;
  auto full = q.submit(cmd);
  REQUIRE(full.status == submit_status::rejected_reusable);
  CHECK(full.issue == submit_issue::capacity);
  CHECK(full.reason.code() == caors::make_error_code(caors::errc::pending));
  REQUIRE_FALSE(cmd.empty());
  root.poll();
  CHECK(q.submit(cmd).status == submit_status::accepted);
  target.reset();
  root.request_close();
  for (unsigned i = 0; i < 6; ++i)
    root.poll();
  CHECK(root.close_status().drained());
}

TEST_CASE("公开提交区分可重试拒绝、已消费拒绝和接纳不明", "[lifecycle]") {
  auto root = create_instance().value();
  auto gpu = open_ready(root);
  auto q = gpu.default_queue();
  auto pending = gpu.request_buffer({256, buffer_usage::copy_dst});
  root.poll();
  auto target = std::move(*pending.try_take()).value();
  auto open = [&] {
    auto encoder = gpu.create_command_encoder().value();
    REQUIRE(encoder.clear_buffer(target.ref(), 0, 256).ok());
    return std::move(encoder).finish().value();
  };
  auto work = open();
  impl::latest_commands->decision = impl::submission_evidence::rejected_reusable;
  CHECK(q.submit(work).status == submit_status::rejected_reusable);
  REQUIRE_FALSE(work.empty());
  impl::latest_commands->decision = impl::submission_evidence::rejected_consumed;
  CHECK(q.submit(work).status == submit_status::rejected_consumed);
  REQUIRE(work.empty());
  work = open();
  target.reset();
  auto* record = impl::latest_commands;
  record->decision = impl::submission_evidence::indeterminate;
  auto receipt = q.submit(work);
  CHECK(receipt.status == submit_status::indeterminate);
  CHECK(receipt.issue == submit_issue::admission_unknown);
  CHECK(receipt.reason.failed());
  CHECK_FALSE(receipt.observer);
  CHECK(work.empty());
  root.request_close();
  root.poll();
  CHECK(gpu.close_status().blocked_on() == close_blocker::safety);
  REQUIRE(record->uses.size() == 1);
  CHECK(record->uses.front().target.use_count() == 1);
  record->safe = true;
  for (unsigned i = 0; i < 5; ++i)
    root.poll();
  CHECK(root.close_status().drained());
  CHECK(gpu.close_status().first_fault() == close_fault::admission_unknown);
}
}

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

namespace {
TEST_CASE("回读副本独立放弃，提交观察者不延长数据寿命", "[lifecycle]") {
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

TEST_CASE("回读等待连续成功、映射及回调结束，失败时禁止发布数据", "[lifecycle]") {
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
