// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../support/drive.h"
#include <array>
#include <caors/execution/manual_executor.h>
#include <caors/platform/detection.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/integrations/caors/gpu_async.h>
#include <granit/integrations/caors/texture_async.h>
#ifndef GRANIT_ASYNC_STANDALONE
#include "../../support/shaders/library.h"
#include <granit/integrations/caors/geometry_async.h>
#include <granit/integrations/caors/standard_async.h>
#endif
#include <optional>
#include <source_location>
#if CAORS_PLATFORM_WEB
#include <emscripten.h>
#else
#include <thread>
#endif

namespace {
namespace gpu = granit::gpu;

void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok) {
    std::fprintf(stderr, "async probe failed at %u\n", unsigned(where.line()));
    std::abort();
  }
}

caors::task<gpu::await_result<void>> observe(gpu::submission item) {
  co_return co_await std::move(item);
}

#ifndef GRANIT_ASYNC_STANDALONE
// 同一逻辑贴图在两个设备各自上传。两级颜色不同，视图覆盖整条链。
caors::task<gpu::texture_view> upload_chain(gpu::device& device) {
  auto texture =
      co_await device.request_texture({2, 2, 1, 2, gpu::texture_format::rgba8_unorm_srgb,
                                       gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
  check(texture.ok());
  std::array<std::byte, 16> base{};
  std::array<std::byte, 4> mip{};
  mip.fill(std::byte{255});
  auto batch = device.create_upload_batch().value();
  check(batch.upload_texture(texture->ref(), {0, 0, 0, 0, 2, 2}, {}, base).ok());
  check(batch.upload_texture(texture->ref(), {1, 0, 0, 0, 1, 1}, {}, mip).ok());
  auto commands = std::move(batch).finish().value();
  auto sent = device.default_queue().submit(commands);
  check(sent.accepted() && sent.observer);
  auto done = co_await std::move(*sent.observer);
  check(done.ok());
  auto view = co_await device.request_texture_view(texture->ref());
  check(view.ok());
  co_return std::move(view).value();
}

caors::task<void> rebind_chain(gpu::device& previous, gpu::device& device,
                               granit::rendering::surface_defaults inputs) {
  namespace rd = granit::rendering;
  using surface = rd::standard_surface;
  rd::material_instance mat(
      surface::create(portable::standard(), rd::forward_inputs::mapped).value());
  auto old = co_await upload_chain(previous);
  rd::surface_maps maps;
  maps.base_color = rd::surface_map{old.ref(), inputs.sampler};
  check(surface::apply(previous, mat, {}, maps).ok());
  auto initial = co_await surface::prepare(previous, mat, inputs).value();
  check(initial.ok() && mat.publish(previous, std::move(initial).value()).ok());
  auto snapshot = mat.current(previous).value();
  auto late = co_await surface::prepare(previous, mat, inputs).value();
  check(late.ok());
  mat.detach_device();
  old.reset();
  auto defaults = co_await rd::create_surface_defaults(device);
  check(defaults.ok());
  check(mat.pending_resources().size() == 2);
  check(surface::apply(device, mat, {}, maps).failed());
  check(surface::prepare(device, mat, defaults->refs()).failed());
  auto fresh = co_await upload_chain(device);
  maps.base_color->view = fresh.ref();
  check(surface::apply(device, mat, {}, maps).failed());
  check(mat.pending_resources().size() == 2);
  maps.base_color->sampler = defaults->sampler.ref();
  check(surface::apply(device, mat, {}, maps).ok() && mat.pending_resources().empty());
  auto ready = co_await surface::prepare(device, mat, defaults->refs()).value();
  check(ready.ok() && mat.publish(device, std::move(ready).value()).ok());
  auto group = mat.current(device).value().group();
  auto stale = mat.publish(device, std::move(late).value());
  check(stale.failed() && stale.error() == rd::material_issue::stale);
  check(mat.current(device).value().group() == group && device.contains(group));
  check(previous.contains(snapshot.group()) && !device.contains(snapshot.group()));
  std::puts("surface-mip-rebuild-ok");
}
#endif

struct probe {
  caors::manual_executor render{8, 8};
  caors::async_runtime runtime;
  gpu::instance root = gpu::create_instance().value();
  using observer = caors::join_handle<gpu::await_result<void>>;
  std::optional<observer> cancelled;
  std::optional<caors::join_handle<void>> task;
  bool closing{};

  caors::task<void> run() {
    // 即时失败也要保留 GPU 领域错误，不能混淆为等待取消或调度失败。
    auto empty = co_await gpu::buffer_request{};
    check(empty.failed());
    auto failure = std::get_if<gpu::request_error>(&empty.error());
    char report[256];
    check(failure && failure->issue == gpu::request_issue::empty &&
          failure->format_fault(report).find("issue=empty ") != std::string_view::npos);
    {
      // 限制暂存，强制双端跨批，验证非紧密源、每行数据和尾级。
      gpu::device_desc limits{};
      limits.budget.staging = 4096;
      auto small = co_await root.request_device(limits);
      check(small.ok());
      gpu::texture_desc desc{65,
                             19,
                             1,
                             2,
                             gpu::texture_format::rgba8_unorm,
                             gpu::texture_usage::sampled | gpu::texture_usage::copy_dst |
                                 gpu::texture_usage::copy_src};
      auto upload = [&] {
        std::array<std::byte, 3 + 18 * 264 + 260> pixels{};
        for (unsigned y = 0; y < 19; ++y)
          std::memset(pixels.data() + 3 + y * 264, int(y + 1), 260);
        std::array<std::byte, 32 * 9 * 4> tail{};
        tail.fill(std::byte{77});
        gpu::texture_upload_source inputs[] = {
            {1, 0, {}, caors::shared_byte_buffer::copy(tail)},
            {0, 0, {3, 264}, caors::shared_byte_buffer::copy(pixels)}};
        return gpu::texture_upload_request::begin(*small, desc, inputs).value();
      }();
      auto image = co_await std::move(upload);
      check(image.ok());
      for (unsigned mip = 0; mip < 2; ++mip) {
        auto view = co_await small->request_texture_view(image->ref(), {mip, 1, 0, 1});
        check(view.ok());
        auto encoder = small->create_command_encoder().value();
        check(encoder.read_texture(view->ref()).ok());
        auto commands = std::move(encoder).finish().value();
        auto receipt = small->default_queue().submit(commands);
        check(receipt.accepted() && receipt.observer && receipt.download);
        auto point = receipt.observer->point();
        receipt.observer.reset();
        auto retired = co_await small->default_queue().wait_until(point);
        check(retired.ok() && small->default_queue().reached(point).value());
        auto result = co_await std::move(*receipt.download);
        check(result.ok());
        auto bytes = result->bytes.view();
        auto row = (desc.width >> mip) * 4;
        check(bytes.size() == row * (desc.height >> mip));
        for (std::size_t i = 0; i < bytes.size(); ++i)
          check(bytes[i] == static_cast<std::byte>(mip ? 77 : i / row + 1));
      }
      std::puts("texture-upload-strips-ok");
    }
    auto opened = co_await root.request_device();
    auto device = std::move(opened).value();
#ifndef GRANIT_ASYNC_STANDALONE
    {
      namespace rd = granit::rendering;
      using surface = rd::standard_surface;
      auto schema = surface::create(portable::standard(), rd::forward_inputs::mapped);
      check(schema.ok());
      rd::material_instance instance(std::move(schema).value());
      auto previous = co_await root.request_device();
      check(previous.ok());
      auto old = co_await rd::create_surface_defaults(*previous);
      check(old.ok());
      auto inputs = old->refs();
      co_await rebind_chain(*previous, device, inputs);
      // 纹理尚未驻留时也要保留最终坐标选择，不能随设备或默认纹理一起丢弃。
      rd::surface_uvs uv{};
      uv.base_color = {.set = rd::surface_uv_set::uv1, .offset = {.25f, .5f}, .rotation = .75f};
      uv.emission.scale = {2, 3};
      const auto start = instance.revision();
      const rd::surface_options options{rd::alpha_mode::mask, rd::surface_sidedness::double_sided,
                                        uv};
      const rd::surface_values values{.metallic = 0.75f};
      check(surface::apply_full(*previous, instance, values, {}, options).ok());
      check(instance.revision() == start + 1);
      const auto before = instance.pack().value();
      check(before.view().size() == surface::mapped_byte_size);
      auto revision = instance.revision();
      auto prepare = [&](const gpu::device& target, rd::surface_defaults defaults) {
        auto pending = surface::prepare(target, instance, defaults);
        check(pending.ok());
        return std::move(pending).value();
      };
      auto initial = co_await prepare(*previous, inputs);
      check(initial.ok());
      // 已就绪候选在重复编辑、跨设备引用或非法坐标被拒后仍能发布。
      check(surface::apply_full(*previous, instance, values, {}, options).ok());
      auto invalid = options;
      invalid.alpha = rd::alpha_mode::blend;
      invalid.uv.normal.rotation = 1;
      check(surface::apply_full(*previous, instance, {}, {}, invalid).failed());
      {
        auto foreign = co_await rd::create_surface_defaults(device);
        check(foreign.ok());
        rd::surface_maps maps{.base_color = rd::surface_map{inputs.white, foreign->refs().sampler}};
        check(surface::apply_full(*previous, instance, {}, maps, {}).failed());
      }
      check(instance.revision() == revision &&
            !instance.has_override(surface::base_color_map).value());
      check(instance.publish(*previous, std::move(initial).value()).ok());
      auto snapshot = instance.current(*previous);
      check(snapshot.ok());
      auto superseded = co_await prepare(*previous, inputs);
      check(superseded.ok());
      auto changed = options;
      changed.alpha = rd::alpha_mode::blend;
      check(surface::apply_full(*previous, instance, values, {}, changed).ok());
      check(instance.revision() == revision + 1 && snapshot->alpha() == rd::alpha_mode::mask);
      auto rejected = instance.publish(*previous, std::move(superseded).value());
      check(rejected.failed() && rejected.error() == rd::material_issue::stale);
      check(surface::apply_full(*previous, instance, values, {}, options).ok());
      revision = instance.revision();
      auto late = co_await prepare(*previous, inputs);
      check(late.ok());
      // 默认输入只用于物理绑定。切换设备后无需恢复逻辑贴图，也不能沿用旧候选。
      instance.detach_device();
      check(instance.pending_resources().empty() && instance.current(*previous).failed());
      check(surface::prepare(device, instance, inputs).failed());
      auto stale = instance.publish(device, std::move(late).value());
      check(stale.failed() && stale.error() == rd::material_issue::stale);
      *old = {};
      check(previous->contains(snapshot->group()));
      previous->request_close();
      {
        auto defaults = co_await rd::create_surface_defaults(device);
        check(defaults.ok());
        auto mixed = defaults->refs();
        mixed.flat_normal = inputs.flat_normal;
        check(surface::prepare(device, instance, mixed).failed());
        auto ready = co_await prepare(device, defaults->refs());
        check(ready.ok() && instance.publish(device, std::move(ready).value()).ok());
      }
      auto restored = instance.current(device);
      check(restored.ok() && instance.revision() == revision);
      check(restored->alpha() == rd::alpha_mode::mask && !restored->discarded());
      check(restored->sidedness() == rd::surface_sidedness::double_sided);
      const auto after = instance.pack().value();
      check(after.view().size() == before.view().size());
      check(std::memcmp(after.view().data(), before.view().data(), before.view().size()) == 0);
      check(!instance.has_override(surface::normal_map).value());
      std::puts("surface-uv-rebuild-ok");
      std::puts("surface-defaults-rebuild-ok");
    }
    {
      namespace rd = granit::rendering;
      float positions[9]{};
      rd::vertex_data streams[] = {{std::as_bytes(std::span(positions)), 12}};
      rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
      std::uint16_t indices[] = {0, 1, 2};
      auto upload = rd::geometry_upload_request::begin(
          device, {3, streams, attrs,
                   rd::index_data{std::as_bytes(std::span(indices)), rd::index_format::uint16}});
      check(upload.ok());
      auto geo = co_await std::move(upload).value();
      check(geo.ok() && geo->valid_for(device) && geo->indices() && geo->indices()->count == 3);
      std::puts("geometry-upload-ok");
    }
#endif
    const std::uint32_t number = 42;
    auto request = device.request_buffer(
        {sizeof(number), gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst});
    auto created = co_await std::move(request);
    auto buffer = std::move(created).value();
    auto encoder = device.create_command_encoder().value();
    check(encoder.upload_buffer(buffer.ref(), 0, std::as_bytes(std::span{&number, 1})).ok());
    check(encoder.read_buffer(buffer.ref(), 0, sizeof(number)).ok());
    auto commands = std::move(encoder).finish().value();
    auto receipt = device.default_queue().submit(commands);
    check(receipt.accepted() && receipt.observer && receipt.download);
    cancelled.emplace(runtime.root_scope()
                          .spawn(observe(*receipt.observer), caors::executor_ref{render})
                          .value());
    auto other =
        runtime.root_scope().spawn(observe(*receipt.observer), caors::executor_ref{render}).value();
    receipt.observer.reset();
    auto result = co_await std::move(*receipt.download);
    auto data = std::move(result).value();
    auto submitted = co_await std::move(other);
    check(submitted.ok());
    auto bytes = data.bytes.view();
    check(bytes.size() == sizeof(number) &&
          std::memcmp(bytes.data(), &number, sizeof(number)) == 0);
  }

  bool tick() {
    if (!task)
      task.emplace(runtime.root_scope().spawn(run(), caors::executor_ref{render}).value());
    root.poll();
    render.poll();
    if (cancelled) {
      // 在下一次 GPU 推进前挂起并取消一个观察者，保留另一份观察和回读。
      check(render.poll() == 2);
      check(cancelled->request_cancel());
      check(render.poll() == 1);
      auto result = std::move(*cancelled).try_get();
      check(result.ok() && result->failed() &&
            std::get<caors::operation_failure>(result->error()).code ==
                caors::operation_errc::cancelled);
      cancelled.reset();
      runtime.close();
      check(!runtime.drained());
    }
    if (!closing && task->ready()) {
      check(std::move(*task).try_get().ok());
      check(runtime.drained());
      root.request_close();
      closing = true;
    }
    if (closing && root.close_status().drained()) {
      check(root.close_status().error().ok());
      render.close();
      std::puts("async-gpu-ok");
      return true;
    }
    return false;
  }
};
} // namespace

#ifdef GRANIT_ASYNC_STANDALONE
int main() {
  static probe app;
#if CAORS_PLATFORM_WEB
  emscripten_set_main_loop(
      [] {
        if (app.tick())
          emscripten_cancel_main_loop();
      },
      0, true);
#else
  if (!granit::test::drive([] { return app.tick(); }, std::chrono::seconds(25))) {
    std::fprintf(stderr, "异步请求超时 closing=%d\n", int(app.closing));
    return 1;
  }
#endif
}
#else
// 复用真实设备验收循环，每次只推进一轮，浏览器可继续交付通知。
bool tick_async_gpu() {
  static std::optional<probe> app;
  if (!app)
    app.emplace();
  if (!app->tick())
    return false;
  app.reset();
  return true;
}
#endif
