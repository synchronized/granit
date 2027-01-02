// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../support/drive.h"
#include "../../support/shaders/matrix_material.h"
#include <caors/platform/detection.h>
#if !CAORS_PLATFORM_WEB
#include "lifecycle_timeout.h"
#endif
#ifdef CAORS_PROFILE_TRACY
#include <caors/profiling/profiling.h>
#endif
#include "../../regression/rendering/graph_case.h"
#include "../../regression/rendering/mask_case.h"
#include "../../regression/rendering/material_case.h"
#include "../../regression/rendering/unlit_case.h"
#ifdef GPU_TEST_IMGUI
#include <granit/integrations/imgui/renderer.h>
#endif
#include <cmath>
#include <granit/gpu/shader_library.h>
#include <granit/gpu/surface_source.h>
#ifdef GPU_TEST_SDL3
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <granit/integrations/sdl3/gpu_surface.h>
namespace sdl = granit::integration::sdl3;
#endif
#if CAORS_PLATFORM_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(GPU_TEST_XCB)
#include <xcb/xcb.h>
#endif

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/render_graph/graph.h>
#include <granit/rendering/geometry.h>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#else
#include <thread>
#endif

namespace {
namespace gpu = granit::gpu;
namespace rg = granit::render_graph;
namespace rd = granit::rendering;

#define CHECK_STEP(expr)                                                                           \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "failed: %s\n", #expr);                                                 \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

// 单项完成与队列连续前缀分别观察。
bool observe(gpu::queue target, gpu::submission submitted) {
  auto ui = submitted;
  auto done = ui.status();
  auto prefix = target.reached(submitted.point());
  return done && !done->failed() && !prefix.failed() && prefix.value();
}

// 分多轮取值，先到的结果保留到其余请求完成。
template <class T> bool collect(gpu::request<T>& pending, T& owner) {
  if (!owner.empty())
    return true;
  auto value = pending.try_take();
  if (!value)
    return false;
  CHECK_STEP(value->ok());
  owner = std::move(*value).value();
  return true;
}
#include "bindings.inc"
#include "pipeline.inc"
#include "recording.inc"
#include "reload.inc"
#include "sample_views.inc"
#include "transfer.inc"
#include "windows.inc"
#ifdef GPU_TEST_IMGUI
#include "../../packaging/imgui/live.h"
#endif
#include "../../stress/submission.inc"
struct session {
#ifdef GPU_TEST_IMGUI
  imgui_case ui{ImTextureFormat_Alpha8}, rgba_ui{ImTextureFormat_RGBA32};
#endif
#ifdef GRANIT_TEST_RELOAD_STAGES
  std::optional<reload_case> reload;
  std::optional<gpu::device> rebuilt;
#endif
  stress_case stress;
  graph_test::scenario graph_case;
  material_test::replacement residency;
  material_test::scenario materials;
  std::optional<mask_test::scenario> mask;
  unlit_test::scenario unlit;
  gpu::buffer_request geometry_request;
  std::optional<gpu::readback> geometry_bytes;
  window_pair windows;
  recording_case recordings;
  transfer_case transfers;
  pipeline_case pipelines;
  sample_views_case samples;
  binding_case bindings;
  gpu::shader_module_request valid_module;
  int loss_order{};
  gpu::instance root;
  gpu::device_request opening;
  gpu::adapter_request selecting;
  std::optional<gpu::device> first;
  std::optional<gpu::device> second;
  gpu::queue borrowed;
  bool inject_buffer{};
  gpu::buffer_request invalid_native;
  gpu::buffer_request allocating;
  gpu::buffer survivor;
  gpu::sampler_request sampler_request;
  gpu::texture_request image_request;
  gpu::texture_view_request view_request;
  gpu::texture_view_request full_request;
  static constexpr gpu::buffer_desc desc{256,
                                         gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst};
  enum class phase {
    initial,
    stressing,
    selecting,
    creating,
    buffers,
    image,
    views,
    sampling,
    modules,
    layouts,
    groups,
    prepare,
    create,
    pipelines,
    recording,
    completion,
    graph_execution,
    geometry,
    materials,
    coverage,
    display,
    returning,
    local_close,
#ifdef GRANIT_TEST_RELOAD_STAGES
    updating,
    reopening,
    preparing_loss,
    recovering_material,
    rebuilding,
#endif
    loss,
    closing
  } step = phase::initial;
  const char* milestone = nullptr;

#if !CAORS_PLATFORM_WEB
  static const char* phase_name(int index) {
    static constexpr const char* names[] = {"initial",
                                            "stressing",
                                            "selecting",
                                            "creating",
                                            "buffers",
                                            "image",
                                            "views",
                                            "sampling",
                                            "modules",
                                            "layouts",
                                            "groups",
                                            "prepare",
                                            "create",
                                            "pipelines",
                                            "recording",
                                            "completion",
                                            "graph_execution",
                                            "geometry",
                                            "materials",
                                            "coverage",
                                            "display",
                                            "returning",
                                            "local_close",
#ifdef GRANIT_TEST_RELOAD_STAGES
                                            "updating",
                                            "reopening",
                                            "preparing_loss",
                                            "recovering_material",
                                            "rebuilding",
#endif
                                            "loss",
                                            "closing"};
    static_assert(std::size(names) == unsigned(phase::closing) + 1);
    return index < 0 ? "none" : names[index];
  }

  void report_timeout(const granit::test::lifecycle_progress& progress, unsigned batches) const {
    auto timing = progress.timing(granit::test::lifecycle_progress::clock::now());
    std::fprintf(stderr, "设备推进超时 phase=%d batches=%u stage=%s %s last_completed=%s\n",
                 int(step), batches, phase_name(int(step)), timing.c_str(),
                 milestone ? milestone : phase_name(progress.previous));
    auto report = [](const char* name, gpu::close_progress status) {
      std::fprintf(stderr, "%s %s\n", name, granit::test::close_summary(status).c_str());
    };
    report("instance", root.close_status());
    if (first)
      report("first", first->close_status());
    if (second)
      report("second", second->close_status());
#ifdef GRANIT_TEST_RELOAD_STAGES
    if (rebuilt)
      report("rebuilt", rebuilt->close_status());
#endif
  }
#endif

  explicit session(gpu::instance instance, bool live, unsigned batches = 0)
      : root(std::move(instance)) {
    if (batches) {
      stress.batches = batches;
      gpu::device_desc desc{};
      desc.submission_capacity = stress_case::capacity;
      opening = root.request_device(desc);
      return;
    }
    auto cancelled = root.request_device();
    CHECK_STEP(!cancelled.try_take());
    cancelled.cancel();
    cancelled.cancel();
    auto result = cancelled.try_take();
    CHECK_STEP(result && result->failed());
    CHECK_STEP(result->error().reason.code() == caors::make_error_code(caors::errc::cancelled));
    auto repeated = cancelled.try_take();
    CHECK_STEP(repeated && repeated->failed());
    CHECK_STEP(repeated->error().issue == gpu::request_issue::already_taken);
    auto empty = gpu::device_request{}.try_take();
    CHECK_STEP(empty && empty->failed() && empty->error().issue == gpu::request_issue::empty);
    CHECK_STEP(!root.close_status().drained());
    if (!live) {
      opening = root.request_device();
      stop();
      auto stopped = opening.try_take();
      CHECK_STEP(stopped && stopped->failed());
      return;
    }
    opening = root.request_device();
  }

#if CAORS_PLATFORM_WEB
  std::optional<gpu::surface> incompatible;
  gpu::adapter_request incompatible_request;
#endif
  void open_windows() {
    windows.create(root);
    gpu::surface_ref refs[] = {windows.left->ref(), windows.right->ref()};
    gpu::device_desc desc{.required_surfaces = refs};
#if CAORS_PLATFORM_WEB
    desc.request_timestamps = !EM_ASM_INT({ return location.search.includes("no-timestamps"); });
#endif
    opening = root.request_device(desc);
#if CAORS_PLATFORM_WEB
    incompatible.emplace(root.create_surface(gpu::surface_source::canvas("#occupied")).value());
    refs[1] = incompatible->ref();
    incompatible_request = root.request_adapter({.required_surfaces = refs});
#endif
  }
  bool startup{};
  bool external_event{};
#if CAORS_PLATFORM_WEB
  bool holding_window{};
#endif
  void exit_during_startup() {
    startup = true;
    root.poll();
    CHECK_STEP(!opening.try_take());
    stop();
    auto cancelled = opening.try_take();
    CHECK_STEP(cancelled && cancelled->failed());
    CHECK_STEP(cancelled->error().reason.code() == caors::make_error_code(caors::errc::cancelled));
    CHECK_STEP(!root.close_status().drained());
#if CAORS_PLATFORM_WEB
    // 不依赖绘制帧。用无关定时器确认请求关闭后宿主仍能运行。
    emscripten_async_call(
        [](void* data) {
          static_cast<session*>(data)->external_event = true;
          std::puts("host-event");
        },
        this, 0);
#else
    external_event = true;
#endif
  }

  void stop() {
    root.request_close();
    root.request_close();
    step = phase::closing;
  }

  bool tick() {
#if CAORS_PLATFORM_WEB
    // 末帧后暂停库推进，等待独立宿主事件。真实队列完成通知此时仍被测试页保留。
    if (holding_window && !EM_ASM_INT({ return Module["windowEvent"] ? 1 : 0; }))
      return false;
#endif
    if (startup && !external_event)
      return false;
    root.poll();
    switch (step) {
    case phase::initial: {
#if CAORS_PLATFORM_WEB
      if (incompatible) {
        auto denied = incompatible_request.try_take();
        if (!denied)
          return false;
        CHECK_STEP(denied->failed() && denied->error().reason.code() ==
                                           caors::make_error_code(caors::errc::unsupported));
        incompatible.reset();
      }
#endif
      auto ready = opening.try_take();
      if (!ready)
        return false;
      if (!ready->ok()) {
        std::fprintf(stderr, "device failed: stage=%u code=%d\n",
                     static_cast<unsigned>(ready->error().stage), ready->error().reason.value());
        std::abort();
      }
      borrowed = ready->value().default_queue();
      first.emplace(std::move(*ready).value());
      if (stress.batches) {
        step = phase::stressing;
        break;
      }
      windows.check(*first);
      CHECK_STEP(first->limits().max_buffer_size >= 256);
      CHECK_STEP(borrowed.check(*first, gpu::queue_operation::compute).ok());
      CHECK_STEP(borrowed.check(*first, static_cast<gpu::queue_operation>(255)).failed());
      CHECK_STEP(first->error().ok());
#ifdef GRANIT_TEST_RELOAD_STAGES
      if (loss_order == 2) {
        materials.start_before_loss(*first);
        step = phase::preparing_loss;
        break;
      }
#endif
      if (loss_order) {
        std::puts("inject-loss");
        if (loss_order == 1)
          stop();
        else
          step = phase::loss;
        break;
      }
      gpu::device_desc impossible{};
      impossible.required_limits.max_buffer_size = (std::numeric_limits<std::uint64_t>::max)();
      selecting = root.request_adapter(impossible);
      step = phase::selecting;
      break;
    }
    case phase::stressing:
      if (stress.tick(*first))
        stop();
      break;
    case phase::selecting: {
      auto selected = selecting.try_take();
      if (!selected)
        return false;
      if (!selected->ok()) {
        CHECK_STEP(!retried);
        CHECK_STEP(selected->error().reason.code() ==
                   caors::make_error_code(caors::errc::unsupported));
        retried = true;
        if (windows.left) {
          gpu::surface_ref refs[] = {windows.left->ref(), windows.right->ref()};
          selecting = root.request_adapter({.required_surfaces = refs});
        } else
          selecting = root.request_adapter({});
        return false;
      }
      CHECK_STEP(retried);
      auto adapter = std::move(*selected).value();
      windows.check(adapter);
      CHECK_STEP(adapter.limits().max_buffer_size >= 256);
      CHECK_STEP(adapter.limits().max_texture_dimension_2d >= 256);
      CHECK_STEP(adapter.limits().max_texture_array_layers >= 6);
      rejected_dimension = adapter.request_device({.required_limits = {0, UINT32_MAX, 0}});
      rejected_layers = adapter.request_device({.required_limits = {0, 0, UINT32_MAX}});
      gpu::device_desc too_large{};
      too_large.required_limits.max_buffer_size = (std::numeric_limits<std::uint64_t>::max)();
      rejected = adapter.request_device(too_large);
      gpu::device_desc desc{};
      desc.required_limits = {256, 256, 6};
      gpu::surface_ref refs[2];
      if (windows.left) {
        refs[0] = windows.left->ref();
        refs[1] = windows.right->ref();
        desc.required_surfaces = refs;
      }
      desc.budget.resources = 1024 * 1024;
      desc.budget.staging = 0;
      desc.budget.readback = 0;
      opening = adapter.request_device(desc);
      // 第二次请求只依赖右侧目标。左侧关闭不能撤销它。
      if (windows.right)
        desc.required_surfaces = std::span(refs).subspan(1);
      duplicate = adapter.request_device(desc);
      step = phase::creating;
      break;
    }
    case phase::creating: {
      if (!checked_dimension) {
        auto denied = rejected_dimension.try_take();
        if (!denied)
          return false;
        CHECK_STEP(denied->failed() && denied->error().required == UINT32_MAX &&
                   denied->error().issue == gpu::request_issue::texture_dimension_limit);
        checked_dimension = true;
      }
      if (!checked_layers) {
        auto denied = rejected_layers.try_take();
        if (!denied)
          return false;
        CHECK_STEP(denied->failed() && denied->error().required == UINT32_MAX &&
                   denied->error().issue == gpu::request_issue::texture_layer_limit);
        checked_layers = true;
      }
      if (!checked_limits) {
        auto denied = rejected.try_take();
        if (!denied)
          return false;
        CHECK_STEP(denied->failed());
        CHECK_STEP(denied->error().stage == gpu::request_stage::device);
        CHECK_STEP(denied->error().required > denied->error().available);
        checked_limits = true;
      }
      auto ready = opening.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      second.emplace(std::move(*ready).value());
      windows.check(*second);
      auto repeated = opening.try_take();
      CHECK_STEP(repeated && repeated->failed() &&
                 repeated->error().issue == gpu::request_issue::already_taken);
      CHECK_STEP(second->limits().max_buffer_size >= 256);
      CHECK_STEP(second->limits().max_texture_dimension_2d >= 256 &&
                 second->limits().max_texture_array_layers >= 6);
      auto color_caps = second->query_format(gpu::texture_format::rgba8_unorm);
      CHECK_STEP(color_caps.ok() && color_caps->filterable && color_caps->blendable &&
                 color_caps->supports_samples(1) && !color_caps->supports_samples(0) &&
                 !color_caps->supports_samples(3) && !color_caps->supports_samples(4));
      auto depth_caps = second->query_format(gpu::texture_format::depth32_float);
      CHECK_STEP(depth_caps.ok() && depth_caps->comparison &&
                 depth_caps->usage ==
                     (gpu::texture_usage::render_attachment | gpu::texture_usage::sampled));
      CHECK_STEP(second->query_format(gpu::texture_format::none).failed());
      gpu::texture_desc probe{32,
                              16,
                              6,
                              1,
                              gpu::texture_format::rgba8_unorm,
                              gpu::texture_usage::sampled | gpu::texture_usage::render_attachment};
      CHECK_STEP(second->check_texture(probe).ok());
      probe.layers = UINT32_MAX;
      auto check = second->check_texture(probe);
      auto denied_image = second->request_texture(probe).try_take();
      CHECK_STEP(check.failed() &&
                 check.error().code() == caors::make_error_code(caors::errc::unsupported));
      CHECK_STEP(denied_image && denied_image->failed() &&
                 denied_image->error().reason.code() == check.error().code());
      probe.width = 0;
      CHECK_STEP(second->check_texture(probe).error().code() ==
                 caors::make_error_code(caors::errc::invalid_argument));
      std::puts("texture-caps-ok");
      CHECK_STEP(borrowed.check(*second, gpu::queue_operation::graphics).failed());
      auto invalid = first->request_buffer({}).try_take();
      CHECK_STEP(invalid && invalid->failed() &&
                 invalid->error().stage == gpu::request_stage::buffer);
      auto oversized = first->request_buffer({UINT64_MAX, desc.usage}).try_take();
      CHECK_STEP(oversized && oversized->failed() &&
                 oversized->error().available == first->limits().max_buffer_size);
      if (inject_buffer)
        invalid_native = first->request_buffer(desc);
      allocating = first->request_buffer(desc);
      auto abandoned = first->request_buffer(desc);
      abandoned.cancel();
      auto cancelled = abandoned.try_take();
      CHECK_STEP(cancelled && cancelled->failed());
      step = phase::buffers;
      break;
    }
    case phase::buffers: {
      if (!windows.configure(*first, *second))
        return false;
      if (inject_buffer) {
        auto rejected_buffer = invalid_native.try_take();
        if (!rejected_buffer)
          return false;
        CHECK_STEP(rejected_buffer->failed());
        CHECK_STEP(rejected_buffer->error().stage == gpu::request_stage::buffer);
        CHECK_STEP(rejected_buffer->error().reason.code() ==
                   caors::make_error_code(caors::errc::backend_failure));
        inject_buffer = false;
        std::puts("buffer-rejected");
      }
      auto ready = allocating.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto buffer = std::move(*ready).value();
      auto id = buffer.ref();
      survivor = std::move(buffer);
      CHECK_STEP(buffer.empty() && first->contains(id) && !second->contains(id));
      auto strict = desc;
      strict.memory = gpu::memory_intent::readback;
      strict.require_mapping = true;
      CHECK_STEP(first->request_buffer(strict).try_take()->error().reason.code() ==
                 caors::make_error_code(caors::errc::unsupported));
      survivor.reset();
      CHECK_STEP(!first->contains(id) && first->query_access(id).failed());
      gpu::texture_desc td{};
      td.usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
                 gpu::texture_usage::sampled;
      CHECK_STEP(first->request_texture(td).try_take()->failed());
      auto unknown = td;
      unknown.width = unknown.height = 4;
      unknown.format = static_cast<gpu::texture_format>(255);
      CHECK_STEP(first->request_texture(unknown).try_take()->failed());
      if (windows.right)
        pipelines.format = td.format = gpu::texture_format::bgra8_unorm;
      td.width = 64;
      td.height = 32;
      td.layers = 3;
      td.mip_levels = 8;
      CHECK_STEP(first->request_texture(td).try_take()->failed());
      td.mip_levels = 7;
      image_request = first->request_texture(td);
      step = phase::image;
      break;
    }
    case phase::image: {
      auto ready = image_request.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto image = std::move(*ready).value();
      auto id = image.ref();
      auto shape = first->describe(id).value();
      CHECK_STEP(shape.width == 64 && shape.layers == 3 && shape.mip_levels == 7);
      auto check_shape = [&](gpu::texture_desc desc) {
        rg::builder builder;
        auto slot = builder.import_texture("image", desc).value();
        CHECK_STEP(builder.read(builder.add_pass("sample").value(), slot.initial()).ok());
        rg::binding inputs[] = {{slot, id}};
        return std::move(builder).finish().value().validate_imports(*first, inputs);
      };
      shape.usage = gpu::texture_usage::sampled;
      CHECK_STEP(check_shape(shape).ok());
      auto wrong = shape;
      wrong.layers--;
      CHECK_STEP(check_shape(wrong).error() == rg::issue::incompatible_resource);
      wrong = shape;
      wrong.usage = gpu::texture_usage::copy_dst;
      CHECK_STEP(check_shape(wrong).error() == rg::issue::incompatible_resource);
      wrong = shape;
      wrong.format = shape.format == gpu::texture_format::rgba8_unorm
                         ? gpu::texture_format::bgra8_unorm
                         : gpu::texture_format::rgba8_unorm;
      CHECK_STEP(check_shape(wrong).error() == rg::issue::incompatible_resource);
      CHECK_STEP(first->contains(id) && !second->contains(id));
      CHECK_STEP(second->request_texture_view(id).try_take()->failed());
      auto rejected = first->request_texture_view(id, {6, 2}).try_take();
      CHECK_STEP(rejected && rejected->failed() &&
                 rejected->error().stage == gpu::request_stage::texture_view);
      CHECK_STEP(first->request_texture_view(id, {0, 1, 2, UINT32_MAX}).try_take()->failed());
      pipelines.colors[0] = first->request_texture_view(id, {1, 1, 0, 1});
      pipelines.colors[1] = first->request_texture_view(id, {1, 1, 1, 1});
      bindings.view_request = first->request_texture_view(id, {0, 1, 0, 1});
      full_request = first->request_texture_view(id);
      view_request = first->request_texture_view(id, {6, 1, 2, 1});
      image.reset();
      CHECK_STEP(check_shape(shape).error() == rg::issue::expired_resource);
      CHECK_STEP(!first->contains(id));
      CHECK_STEP(first->request_texture_view(id).try_take()->failed());
      step = phase::views;
      break;
    }
    case phase::views: {
      if (!full.empty() || take_full()) {
        auto ready = view_request.try_take();
        if (!ready)
          return false;
        CHECK_STEP(ready->ok());
        auto view = std::move(*ready).value();
        auto id = view.ref();
        CHECK_STEP(first->contains(id) && !second->contains(id));
        view.reset();
        CHECK_STEP(!first->contains(id) && first->contains(full.ref()));
      } else
        return false;
      gpu::sampler_desc filtering{};
      filtering.mag_filter = static_cast<gpu::filter_mode>(255);
      auto failed = first->request_sampler(filtering).try_take();
      CHECK_STEP(failed && failed->failed() &&
                 failed->error().stage == gpu::request_stage::sampler);
      filtering.min_filter = filtering.mag_filter = filtering.mip_filter = gpu::filter_mode::linear;
      filtering.address_u = gpu::address_mode::repeat;
      filtering.address_v = gpu::address_mode::mirror_repeat;
      sampler_request = first->request_sampler(filtering);
      step = phase::sampling;
      break;
    }
    case phase::sampling: {
      auto ready = sampler_request.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto id = ready->value().ref();
      auto moved = std::move(*ready).value();
      CHECK_STEP(first->contains(id) && !second->contains(id));
      moved.reset();
      CHECK_STEP(!first->contains(id));
      // 请求返回后立即释放整个临时库，验证设备复制代码。
      auto format = gpu::target_shader_format();
      // 目标检查必须先于代码校验。运行库不会保留另一端的模块。
      constexpr std::uint32_t header[] = {0x07230203u, 0x10000u, 0, 1, 0};
      auto wrong = format == gpu::shader_format::wgsl
                       ? gpu::shader_code::from_native<gpu::shader_format::spirv>(header)
                       : gpu::shader_code::from_native<gpu::shader_format::wgsl>(
                             "@compute @workgroup_size(1) fn main() {}");
      {
        auto temporary = portable::load_fixtures().find_program("test", "empty");
        CHECK_STEP(temporary && temporary->compute);
        valid_module = first->request_shader_module(temporary->compute->code);
      }
      auto mismatch = first->request_shader_module(wrong).try_take();
      CHECK_STEP(mismatch && mismatch->failed());
      CHECK_STEP(mismatch->error().issue == gpu::request_issue::wrong_shader_target);
      step = phase::modules;
      break;
    }
    case phase::modules: {
      auto ready = valid_module.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto module = std::move(*ready).value();
      auto id = module.ref();
      CHECK_STEP(first->contains(id) && !second->contains(id));
      module.reset();
      CHECK_STEP(!first->contains(id));
      auto cancelled = first->request_shader_module(portable::program("empty")->compute->code);
      cancelled.cancel();
      CHECK_STEP(cancelled.try_take()->failed());
      bindings.start(*first);
      step = phase::layouts;
      break;
    }
    case phase::layouts:
      if (!bindings.bind(*first, *second))
        return false;
      step = phase::groups;
      break;
    case phase::groups: {
      if (!bindings.done(*first, *second))
        return false;
      if (first->pipeline_limits().driver_cache) {
        auto snapshot = first->export_driver_cache();
        CHECK_STEP(snapshot.ok());
        auto bytes = snapshot.value().view();
        CHECK_STEP(bytes.size() >= 56);
        CHECK_STEP(first->import_driver_cache(bytes.first(bytes.size() - 1)).failed());
        // 分别破坏封装、驱动版本、校验值、设备标识与最后一个负载字节。
        for (std::size_t i :
             {std::size_t{0}, std::size_t{8}, std::size_t{16}, std::size_t{36}, bytes.size() - 1}) {
          bytes[i] ^= std::byte{1};
          auto rejected_cache = first->import_driver_cache(bytes);
          CHECK_STEP(rejected_cache.failed() &&
                     rejected_cache.error().code() ==
                         caors::make_error_code(caors::errc::invalid_argument));
          bytes[i] ^= std::byte{1};
        }
      } else {
        auto unavailable = first->import_driver_cache({});
        CHECK_STEP(unavailable.failed() &&
                   unavailable.error().code() == caors::make_error_code(caors::errc::unsupported));
      }
      pipelines.start(*first, *second);
      step = phase::prepare;
      break;
    }
    case phase::prepare:
      if (!samples.tick(*first) || !pipelines.prepare(*first))
        return false;
      step = phase::create;
      break;
    case phase::create:
      if (!pipelines.create(*first, *second))
        return false;
      step = phase::pipelines;
      break;
    case phase::pipelines: {
      if (!pipelines.done(*first, *second))
        return false;
      recordings.start(*first, *second);
      step = phase::recording;
      break;
    }
    case phase::recording:
      if (!recordings.run(*first, *second))
        return false;
      step = phase::completion;
      break;
    case phase::completion: {
      if (!recordings.completed->status())
        return false;
      CHECK_STEP(observe(borrowed, *recordings.completed));
      if (!transfers.run(*first, pipelines.format))
        return false;
      // verified 成功后会归还观察者，须在其他可能等待的步骤之后调用。
      auto stats = first->memory_usage().value();
      if (stats.staging.in_flight || stats.readback.in_flight)
        return false;
      CHECK_STEP(stats.staging.backing && stats.staging.reusable && !stats.staging.logical);
      CHECK_STEP(!stats.readback.backing);
      auto tail = recordings.tail->status();
      if (!tail || !pipelines.measured(*first) || !pipelines.verified())
        return false;
      CHECK_STEP(tail->ok() && tail->value().bytes.view().back() == std::byte{73});
      graph_case.start(*first);
      step = phase::graph_execution;
      break;
    }
    case phase::graph_execution: {
      if (!graph_case.step(*first, *second))
        return false;
      auto usage = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst |
                   gpu::buffer_usage::vertex | gpu::buffer_usage::index;
      geometry_request = first->request_buffer({60, usage});
      step = phase::geometry;
      break;
    }
    case phase::geometry: {
      constexpr std::uint16_t indices[] = {0, 1, 2, 2, 3, 0};
      if (!geometry_bytes) {
        auto result = geometry_request.try_take();
        if (!result)
          return false;
        CHECK_STEP(result->ok());
        auto owner = std::move(*result).value();
        auto id = owner.ref();
        CHECK_STEP(rd::geometry_buffer::adopt(*second, std::move(owner)).failed());
        CHECK_STEP(!owner.empty());
        auto model = [&]() {
          auto data = rd::geometry_buffer::adopt(*first, std::move(owner)).value();
          rd::vertex_stream streams[] = {{data, 0, 12}};
          rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
          rd::index_stream elements{data, 48, 6, rd::index_format::uint16};
          auto quad = rd::geometry::create(*first, 4, streams, attrs, elements).value();
          rd::primitive parts[] = {{quad, 0, 3, 0}, {quad, 3, 3, 1}};
          CHECK_STEP(rd::mesh::create(*second, parts, 2).failed());
          CHECK_STEP(rd::mesh::create(*first, parts, 1).failed());
          return rd::mesh::create(*first, parts, 2).value();
        }();
        CHECK_STEP(owner.empty() && first->contains(id));
        CHECK_STEP(model.primitives().size() == 2 && model.material_slots() == 2);
        auto& index = *model.primitives().back().source.indices();
        auto encoder = first->create_command_encoder().value();
        CHECK_STEP(
            encoder
                .upload_buffer(index.buffer.ref(), index.offset, std::as_bytes(std::span(indices)))
                .ok());
        CHECK_STEP(encoder.read_buffer(index.buffer.ref(), index.offset, sizeof indices).ok());
        auto command = std::move(encoder).finish().value();
        gpu::resource_info path[2]{};
        CHECK_STEP(first->inspect(id, path).value().written == 1);
        auto record = path[0].id;
        CHECK_STEP(record && path[0].public_ids == 1 && second->inspect(id, path).failed());
        model = {};
        CHECK_STEP(!first->contains(id) && first->inspect(id, path).failed());
        auto recorded = command.inspect(path).value();
        CHECK_STEP(recorded.written == 2 && !recorded.truncated);
        CHECK_STEP(path[0].id == record && path[1].id == record && !path[0].public_ids);
        auto submitted = borrowed.submit(command);
        CHECK_STEP(submitted.status == gpu::submit_status::accepted && submitted.download);
        CHECK_STEP(submitted.observer && command.inspect(path).failed());
        auto held = borrowed.inspect(submitted.observer->point(), path).value();
        CHECK_STEP(held.written == 2 && path[1].id == record && !path[1].public_ids);
        std::puts("resource-inspection-ok");
        geometry_bytes = submitted.download;
        auto waited = borrowed.wait_for(submitted.observer->point(), std::chrono::milliseconds{2});
#if CAORS_PLATFORM_WEB
        CHECK_STEP(waited.failed());
#else
        CHECK_STEP(waited.ok() && waited.value() != gpu::wait_status::device_lost);
        CHECK_STEP((waited.value() == gpu::wait_status::completed) ==
                   borrowed.reached(submitted.observer->point()).value());
#endif
        std::puts("queue-wait-ok");
        return false;
      }
      auto ready = geometry_bytes->status();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok() && std::ranges::equal(ready->value().bytes.view(),
                                                   std::as_bytes(std::span(indices))));
      geometry_bytes.reset();
      std::puts("geometry-retained-ok");
      materials.start(*first);
      step = phase::materials;
      break;
    }
    case phase::materials: {
      if (!residency.advance(*second))
        return false;
      milestone = "residency";
#ifdef GPU_TEST_IMGUI
      if (!ui.advance(*first, *second) || !rgba_ui.advance(*first, *second))
        return false;
      milestone = "imgui";
#endif
      if (!materials.advance(*first, *second))
        return false;
      milestone = "material_publication";
      if (!unlit.advance(*first, windows.chain ? &*windows.chain : nullptr))
        return false;
      milestone = nullptr;
      mask.emplace();
      step = phase::coverage;
      break;
    }
    case phase::coverage: {
      if (!mask->advance(*first))
        return false;
      mask.reset();
#ifdef GRANIT_TEST_RELOAD_STAGES
      reload.emplace();
      reload->start(*first);
      step = phase::updating;
      break;
    }
    case phase::updating: {
      if (!reload->advance(*first))
        return false;
#endif
      step = phase::display;
      break;
    }
    case phase::display: {
      auto frame = recordings.frames->try_begin();
      if (frame.failed()) {
        CHECK_STEP(frame.error().issue == gpu::frame_issue::busy);
        return false;
      }
      if (windows.chain) {
        auto& chain = *windows.chain;
        if (chain.state() == gpu::target_state::outdated) {
          CHECK_STEP(chain.request_reconfigure(windows.config).ok());
          return false;
        }
        auto acquired = chain.try_acquire();
        if (acquired.failed()) {
          CHECK_STEP(acquired.error().issue == gpu::acquire_issue::not_ready);
          return false;
        }
        auto image = std::move(acquired).value();
        auto encoder = frame.value().create_command_encoder().value();
        frame.value().end();
        auto color = chain.configuration().value().color.format;
        auto pipeline =
            color == pipelines.format ? pipelines.graphics.ref() : pipelines.mismatch.ref();
        const gpu::bind_group_ref groups[] = {pipelines.sampling[0].ref(),
                                              pipelines.sampling[0].ref()};
        const std::uint32_t offsets[] = {pipelines.tint_offset[0], 0};
        CHECK_STEP(
            encoder.begin_render_pass(image.view(), gpu::attachment_load::clear, groups).ok());
        CHECK_STEP(encoder.draw(pipeline, 3, offsets).ok());
        CHECK_STEP(encoder.end_pass().ok());
        auto commands = std::move(encoder).finish().value();
#if CAORS_PLATFORM_WEB
        holding_window = true;
        std::puts("hold-window-progress");
#endif
        auto submitted = borrowed.submit(commands);
        CHECK_STEP(submitted.observer);
        auto result = chain.present(image, submitted.observer->point());
        CHECK_STEP(result.error.ok() && image.empty());
        std::puts("window-draw-ok");
        chain.request_close();
        CHECK_STEP(chain.configuration().failed());
      }
      auto pending = first->request_buffer(desc);
      first->request_close();
      CHECK_STEP(first->pipeline_limits().max_bind_groups == 0);
      CHECK_STEP(first->query_format(gpu::texture_format::rgba8_unorm).failed());
      CHECK_STEP(first->check_texture({}).failed());
      CHECK_STEP(first->export_driver_cache().failed() && first->import_driver_cache({}).failed());
      CHECK_STEP(first->create_command_encoder().failed());
      auto closed = borrowed.submit(recordings.held);
      CHECK_STEP(closed.status == gpu::submit_status::rejected_reusable &&
                 closed.issue == gpu::submit_issue::closed && closed.reason.failed());
      CHECK_STEP(pending.try_take()->failed());
      CHECK_STEP(first->request_buffer(desc).try_take()->error().issue ==
                 gpu::request_issue::closed);
      CHECK_STEP(borrowed.check(*first, gpu::queue_operation::graphics).failed());
      step = phase::returning;
      break;
    }
    case phase::returning:
      CHECK_STEP(!first->close_status().drained());
#if CAORS_PLATFORM_WEB
      if (holding_window) {
        CHECK_STEP(!windows.chain->close_status().drained());
        holding_window = false;
        std::puts("release-window-progress");
        return false;
      }
#endif
      if (first->close_status().blocked_on() != gpu::close_blocker::recording)
        return false;
#if !CAORS_PLATFORM_WEB
      std::thread([work = std::move(recordings.held)]() mutable { work.reset(); }).join();
#else
      recordings.held.reset();
#endif
      step = phase::local_close;
      break;
    case phase::local_close:
      if (!checked_duplicate) {
        auto result = duplicate.try_take();
        if (!result)
          return false;
#if CAORS_PLATFORM_WEB
        if (!reselected) {
          CHECK_STEP(result->failed() &&
                     result->error().issue == gpu::request_issue::adapter_consumed);
          duplicate = root.request_device();
          reselected = true;
          return false;
        }
#endif
        CHECK_STEP(result->ok());
        checked_duplicate = true;
      }
      if (!first->close_status().drained())
        return false;
      CHECK_STEP(recordings.frames->close_status().drained());
      CHECK_STEP(pipelines.saved.view().size() == 48 && pipelines.saved.view()[0] == std::byte{21});
      CHECK_STEP(second->default_queue().check(*second, gpu::queue_operation::transfer).ok());
      CHECK_STEP(!second->close_status().drained());
      CHECK_STEP(!first->contains(full.ref()));
      full.reset();
#ifdef GRANIT_TEST_RELOAD_STAGES
      opening = root.request_device();
      step = phase::reopening;
      break;
    case phase::preparing_loss:
      if (!materials.recover(*first, true))
        return false;
      std::puts("inject-loss");
      step = phase::loss;
      break;
    case phase::reopening: {
      auto opened = opening.try_take();
      if (!opened)
        return false;
      CHECK_STEP(opened->ok());
      rebuilt.emplace(std::move(*opened).value());
      materials.start_recovery(*rebuilt);
      step = phase::recovering_material;
      break;
    }
    case phase::recovering_material: {
      if (!materials.recover(*rebuilt))
        return false;
      if (loss_order) {
        std::puts("loss-rebind-ok");
        stop();
        break;
      }
      reload->start(*rebuilt);
      step = phase::rebuilding;
      break;
    }
    case phase::rebuilding:
      if (!reload->advance(*rebuilt))
        return false;
      reload.reset();
#endif
      // 请求进入后端后即撤销观察，实例仍必须能排空。
      {
        auto abandoned = root.request_device();
        root.poll();
      }
      stop();
      break;
    case phase::loss:
      if (!first->close_status().device_lost())
        return false;
      CHECK_STEP(first->error().failed());
#ifdef GRANIT_TEST_RELOAD_STAGES
      materials.on_loss(*first);
      opening = root.request_device();
      step = phase::reopening;
#else
      stop();
#endif
      break;
    case phase::closing:
      if (stress.batches)
        CHECK_STEP(stress_case::clock::now() < stress.deadline);
      if (!root.close_status().drained())
        return false;
      CHECK_STEP(root.close_status().error().failed() == (loss_order != 0));
      CHECK_STEP(root.close_status().device_lost() == (loss_order != 0));
      char report[128];
      auto text = root.close_status().format_fault(report);
      CHECK_STEP(text.empty() == (loss_order == 0));
      if (loss_order) {
        CHECK_STEP(text.starts_with("first=device_lost "));
        CHECK_STEP(text.ends_with("device_lost=true blocked_on=none drained=true"));
        std::puts("fault-report-ok");
        CHECK_STEP(first->close_status().first_fault() == gpu::close_fault::device_lost);
        CHECK_STEP(first->close_status().drained());
        CHECK_STEP(first->error().failed());
      }
      CHECK_STEP(!second || second->close_status().drained());
      CHECK_STEP(root.close_status().blocked_on() == gpu::close_blocker::none);
      CHECK_STEP(root.close_status().first_fault() ==
                 (loss_order ? gpu::close_fault::device_lost : gpu::close_fault::none));
      if (transfers.saved)
        for (unsigned i = 0; i < 4; ++i)
          CHECK_STEP(transfers.saved->bytes.view()[i] == std::byte(i + 8));
      if (stress.batches) {
        CHECK_STEP(first->close_status().drained() && first->memory_usage().failed());
        std::puts("stress-drained");
      }
      windows.release();
      if (startup)
        std::puts("startup-drained");
      auto refused = root.request_device().try_take();
      CHECK_STEP(refused && refused->failed());
      CHECK_STEP(refused->error().issue == gpu::request_issue::closed);
      return true;
    }
    return false;
  }
  gpu::texture_view full;
  bool take_full() {
    auto ready = full_request.try_take();
    if (!ready)
      return false;
    CHECK_STEP(ready->ok());
    full = std::move(*ready).value();
    return true;
  }
  gpu::device_request duplicate;
  bool checked_duplicate = false;
#if CAORS_PLATFORM_WEB
  bool reselected = false;
#endif
  gpu::device_request rejected, rejected_dimension, rejected_layers;
  bool checked_dimension{}, checked_layers{};
  bool checked_limits = false;
  bool retried = false;
};
} // namespace

#ifdef GRANIT_TEST_ASYNC
bool tick_async_gpu();
#endif

int main(int argc, char** argv) {
  gpu::instance_desc config;
  bool surfaces = false;
#if CAORS_PLATFORM_WINDOWS || CAORS_PLATFORM_WEB || defined(GPU_TEST_XCB)
  surfaces = argc > 2 && std::string_view(argv[2]) == "surfaces";
#if CAORS_PLATFORM_WINDOWS
  gpu::surface_kind kinds[] = {gpu::surface_kind::win32};
#ifdef GPU_TEST_SDL3
  if (surfaces) {
    CHECK_STEP(SDL_Init(SDL_INIT_VIDEO));
    kinds[0] = sdl::presentation_source().value();
  }
#endif
#elif defined(GPU_TEST_XCB)
  gpu::surface_kind kinds[] = {gpu::surface_kind::xcb};
#else
  gpu::surface_kind kinds[] = {gpu::surface_kind::canvas};
#endif
  if (surfaces)
    config.presentation_sources = kinds;
#endif
  auto created = gpu::create_instance(config);
  CHECK_STEP(created.ok());
  const bool startup = argc > 2 && std::string_view(argv[2]) == "startup";
  const bool live = argc > 1 && std::string_view(argv[1]) == "--live";
  const auto mode = live && argc > 2 ? std::string_view(argv[2]) : std::string_view{};
  const unsigned batches = mode == "stress" ? 256 : mode == "stress-long" ? 4096 : 0;
#if CAORS_PLATFORM_WEB
  if (live) {
    static std::optional<session> app;
#ifdef GRANIT_TEST_ASYNC
    static const bool check_async = mode.empty() || surfaces;
#endif
    app.emplace(std::move(created).value(), true, batches);
    if (surfaces)
      app->open_windows();
    else if (startup)
      app->exit_during_startup();
    else if (argc > 2 && std::string_view(argv[2]) == "buffer-error")
      app->inject_buffer = true;
    else if (argc > 2 && !batches)
      app->loss_order = std::string_view(argv[2]) == "close-first" ? 1 : 2;
    emscripten_set_main_loop(
        [] {
          if (app && !app->tick())
            return;
          app.reset();
#ifdef GRANIT_TEST_ASYNC
          if (check_async && !tick_async_gpu())
            return;
#endif
          emscripten_cancel_main_loop();
          std::puts("gpu-live-ok");
        },
        100, 0);
    return 0;
  }
#endif
  session app_local(std::move(created).value(), live, batches);
  if (surfaces)
    app_local.open_windows();
  if (startup)
    app_local.exit_during_startup();
#if CAORS_PLATFORM_WEB
  // 无设备用例必须在第一轮完成，不得阻塞浏览器。
  if (!app_local.tick())
    return 1;
#else
  using clock = std::chrono::steady_clock;
  granit::test::lifecycle_progress progress{clock::now()};
  auto advance = [&] {
    const auto before = app_local.step;
    if (app_local.tick())
      return true;
    progress.observe(int(before), int(app_local.step), clock::now);
#if CAORS_PLATFORM_WINDOWS
#ifdef GPU_TEST_SDL3
    if (surfaces)
      SDL_PumpEvents();
#endif
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
#endif
    return false;
  };
  const auto deadline = progress.start + std::chrono::seconds(batches ? 165 : 35);
  if (!granit::test::drive_until(advance, clock::now, std::this_thread::yield, deadline)) {
    app_local.report_timeout(progress, batches);
    return 1;
  }
#ifdef GRANIT_TEST_ASYNC
  if (live && mode.empty() && !granit::test::drive(tick_async_gpu, std::chrono::seconds(5))) {
    std::fputs("异步交付未排空\n", stderr);
    return 1;
  }
#endif
#endif
  std::puts(live ? "gpu-live-ok" : "gpu-close-ok");
}
