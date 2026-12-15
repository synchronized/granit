// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/gpu/device.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <chrono>
#include <thread>
#endif

namespace {
namespace gpu = granit::gpu;

#define CHECK_STEP(expr)                                                                           \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "failed: %s\n", #expr);                                                 \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

// 独立消费者只依赖安装头。M2 的公开命令生产者就绪后再串联运行。
[[maybe_unused]] bool observe(gpu::queue target, gpu::submission submitted) {
  auto ui = submitted;
  auto done = ui.status();
  auto prefix = target.reached(submitted.point());
  return done && !done->failed() && !prefix.failed() && prefix.value();
}

// 对应 shader.comp。用 glslc --target-env=vulkan1.3 -O 编译并用 spirv-val 校验。
// 固定样例避免向安装消费者引入宿主工具链。
constexpr std::uint32_t compute_words[] = {
    0x07230203u, 0x00010600u, 0x000d000bu, 0x00000006u, 0x00000000u, 0x00020011u, 0x00000001u,
    0x0006000bu, 0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu,
    0x00000000u, 0x00000001u, 0x0005000fu, 0x00000005u, 0x00000004u, 0x6e69616du, 0x00000000u,
    0x00060010u, 0x00000004u, 0x00000011u, 0x00000001u, 0x00000001u, 0x00000001u, 0x00020013u,
    0x00000002u, 0x00030021u, 0x00000003u, 0x00000002u, 0x00050036u, 0x00000002u, 0x00000004u,
    0x00000000u, 0x00000003u, 0x000200f8u, 0x00000005u, 0x000100fdu, 0x00010038u};
constexpr std::string_view compute_text = "@compute @workgroup_size(1) fn main() {}";
struct session {
  gpu::shader_module_request valid_module;
  gpu::shader_module_request invalid_module;
  bool saw_invalid{};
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
    selecting,
    creating,
    buffers,
    image,
    views,
    sampling,
    modules,
    local_close,
    loss,
    closing
  } step = phase::initial;

  explicit session(gpu::instance instance, bool live) : root(std::move(instance)) {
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

  bool startup{};
  bool external_event{};
  void exit_during_startup() {
    startup = true;
    root.poll();
    CHECK_STEP(!opening.try_take());
    stop();
    auto cancelled = opening.try_take();
    CHECK_STEP(cancelled && cancelled->failed());
    CHECK_STEP(cancelled->error().reason.code() == caors::make_error_code(caors::errc::cancelled));
    CHECK_STEP(!root.close_status().drained());
#ifdef __EMSCRIPTEN__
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
    if (startup && !external_event)
      return false;
    root.poll();
    switch (step) {
    case phase::initial: {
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
      CHECK_STEP(first->limits().max_buffer_size >= 256);
      CHECK_STEP(borrowed.check(*first, gpu::queue_operation::compute).ok());
      CHECK_STEP(borrowed.check(*first, static_cast<gpu::queue_operation>(255)).failed());
      CHECK_STEP(first->error().ok());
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
    case phase::selecting: {
      auto selected = selecting.try_take();
      if (!selected)
        return false;
      if (!selected->ok()) {
        CHECK_STEP(!retried);
        CHECK_STEP(selected->error().reason.code() ==
                   caors::make_error_code(caors::errc::unsupported));
        retried = true;
        selecting = root.request_adapter({});
        return false;
      }
      CHECK_STEP(retried);
      auto adapter = std::move(*selected).value();
      CHECK_STEP(adapter.limits().max_buffer_size >= 256);
      gpu::device_desc too_large{};
      too_large.required_limits.max_buffer_size = (std::numeric_limits<std::uint64_t>::max)();
      rejected = adapter.request_device(too_large);
      gpu::device_desc desc{};
      desc.required_limits.max_buffer_size = 256;
      opening = adapter.request_device(desc);
      duplicate = adapter.request_device(desc);
      step = phase::creating;
      break;
    }
    case phase::creating: {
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
      auto repeated = opening.try_take();
      CHECK_STEP(repeated && repeated->failed() &&
                 repeated->error().issue == gpu::request_issue::already_taken);
      CHECK_STEP(second->limits().max_buffer_size >= 256);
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
      survivor.reset();
      CHECK_STEP(!first->contains(id));
      gpu::texture_desc td{};
      td.usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src;
      CHECK_STEP(first->request_texture(td).try_take()->failed());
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
      CHECK_STEP(first->contains(id) && !second->contains(id));
      CHECK_STEP(second->request_texture_view(id).try_take()->failed());
      auto rejected = first->request_texture_view(id, {6, 2}).try_take();
      CHECK_STEP(rejected && rejected->failed() &&
                 rejected->error().stage == gpu::request_stage::texture_view);
      CHECK_STEP(first->request_texture_view(id, {0, 1, 2, UINT32_MAX}).try_take()->failed());
      full_request = first->request_texture_view(id);
      view_request = first->request_texture_view(id, {6, 1, 2, 1});
      image.reset();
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
#ifdef __EMSCRIPTEN__
      auto wrong = gpu::shader_code::validated_spirv(compute_words);
      invalid_module =
          first->request_shader_module(gpu::shader_code::wgsl("@compute fn broken( {"));
      std::string temporary(compute_text);
      valid_module = first->request_shader_module(gpu::shader_code::wgsl(temporary));
#else
      auto wrong = gpu::shader_code::wgsl(compute_text);
      auto truncated = std::span(compute_words).first(6);
      invalid_module = first->request_shader_module(gpu::shader_code::validated_spirv(truncated));
      auto temporary = std::to_array(compute_words);
      valid_module = first->request_shader_module(gpu::shader_code::validated_spirv(temporary));
#endif
      auto mismatch = first->request_shader_module(wrong).try_take();
      CHECK_STEP(mismatch && mismatch->failed());
      CHECK_STEP(mismatch->error().issue == gpu::request_issue::wrong_shader_target);
      step = phase::modules;
      break;
    }
    case phase::modules: {
      if (!saw_invalid) {
        auto bad = invalid_module.try_take();
        if (!bad)
          return false;
        CHECK_STEP(bad->failed() && bad->error().stage == gpu::request_stage::shader_module);
        CHECK_STEP(bad->error().issue == gpu::request_issue::invalid_shader);
#ifdef __EMSCRIPTEN__
        CHECK_STEP(bad->error().line == 1 && bad->error().column > 0);
#endif
        saw_invalid = true;
      }
      auto ready = valid_module.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto module = std::move(*ready).value();
      auto id = module.ref();
      CHECK_STEP(first->contains(id) && !second->contains(id));
      module.reset();
      CHECK_STEP(!first->contains(id));
#ifdef __EMSCRIPTEN__
      auto cancelled = first->request_shader_module(gpu::shader_code::wgsl(compute_text));
#else
      auto cancelled =
          first->request_shader_module(gpu::shader_code::validated_spirv(compute_words));
#endif
      cancelled.cancel();
      CHECK_STEP(cancelled.try_take()->failed());
      auto pending = first->request_buffer(desc);
      first->request_close();
      CHECK_STEP(pending.try_take()->failed());
      CHECK_STEP(first->request_buffer(desc).try_take()->error().issue ==
                 gpu::request_issue::closed);
      CHECK_STEP(borrowed.check(*first, gpu::queue_operation::graphics).failed());
      step = phase::local_close;
      break;
    }
    case phase::local_close:
      if (!checked_duplicate) {
        auto result = duplicate.try_take();
        if (!result)
          return false;
#ifdef __EMSCRIPTEN__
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
      CHECK_STEP(second->default_queue().check(*second, gpu::queue_operation::transfer).ok());
      CHECK_STEP(!second->close_status().drained());
      CHECK_STEP(!first->contains(full.ref()));
      full.reset();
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
      stop();
      break;
    case phase::closing:
      if (!root.close_status().drained())
        return false;
      CHECK_STEP(root.close_status().error().failed() == (loss_order != 0));
      CHECK_STEP(root.close_status().device_lost() == (loss_order != 0));
      if (loss_order) {
        CHECK_STEP(first->close_status().first_fault() == gpu::close_fault::device_lost);
        CHECK_STEP(first->close_status().drained());
        CHECK_STEP(first->error().failed());
      }
      CHECK_STEP(!second || second->close_status().drained());
      CHECK_STEP(root.close_status().blocked_on() == gpu::close_blocker::none);
      CHECK_STEP(root.close_status().first_fault() ==
                 (loss_order ? gpu::close_fault::device_lost : gpu::close_fault::none));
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
#ifdef __EMSCRIPTEN__
  bool reselected = false;
#endif
  gpu::device_request rejected;
  bool checked_limits = false;
  bool retried = false;
};
} // namespace

int main(int argc, char** argv) {
  auto created = gpu::create_instance({});
  CHECK_STEP(created.ok());
  const bool startup = argc > 2 && std::string_view(argv[2]) == "startup";
  const bool live = argc > 1 && std::string_view(argv[1]) == "--live";
#ifdef __EMSCRIPTEN__
  if (live) {
    static std::optional<session> app;
    app.emplace(std::move(created).value(), true);
    if (startup)
      app->exit_during_startup();
    else if (argc > 2 && std::string_view(argv[2]) == "buffer-error")
      app->inject_buffer = true;
    else if (argc > 2)
      app->loss_order = std::string_view(argv[2]) == "close-first" ? 1 : 2;
    emscripten_set_main_loop(
        [] {
          if (app->tick()) {
            emscripten_cancel_main_loop();
            app.reset();
            std::puts("gpu-live-ok");
          }
        },
        100, 0);
    return 0;
  }
#endif
  session app_local(std::move(created).value(), live);
  if (startup)
    app_local.exit_during_startup();
  while (!app_local.tick()) {
#ifdef __EMSCRIPTEN__
    // 无设备用例在首次推进前已关闭，不允许依赖浏览器事件。
    return 1;
#else
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
  }
  std::puts(live ? "gpu-live-ok" : "gpu-close-ok");
}
