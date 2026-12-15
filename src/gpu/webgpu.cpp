// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "recording.h"
#include <granit/gpu/backend.h>

#include <caors/platform/config.h>
#include <cstring>
#include <emscripten.h>
#include <memory>
#include <new>
#include <webgpu/webgpu.h>

static_assert(CAORS_PLATFORM_WEB && !caors::config::has_background_threads,
              "WebGPU 当前按 Web 单线程事件循环推进");

namespace granit::gpu {
backend compiled_backend() noexcept { return backend::webgpu; }

namespace detail {

// 固定实际 Canvas，不能在异步请求时按同名选择器重新绑定。
// clang-format off
EM_JS(int, hold_canvas, (unsigned key, const char* text, unsigned length), {
  try {
    const canvas = document.querySelector(UTF8ToString(text, length));
    if (!(canvas instanceof HTMLCanvasElement) || !canvas.isConnected) return 0;
    const records = Module['granitCanvas'] || (Module['granitCanvas'] = new Map());
    if (Array.from(records.values()).includes(canvas)) return 0;
    records.set(key, canvas);
    return 1;
  } catch (_) { return 0; }
});
EM_JS(int, inspect_canvas, (unsigned key), {
  try {
    const canvas = Module['granitCanvas'].get(key);
    if (!canvas || !canvas.isConnected) return 0;
    if (!navigator.gpu || !canvas.getContext('webgpu')) return -1;
    return navigator.gpu.getPreferredCanvasFormat() === 'bgra8unorm' ? 2 : 1;
  } catch (_) { return -1; }
});
EM_JS(int, same_canvas, (unsigned key, const char* text), {
  try { return document.querySelector(UTF8ToString(text)) === Module['granitCanvas'].get(key); }
  catch (_) { return 0; }
});
EM_JS(void, begin_canvas_use, (unsigned key), {
  const active = Module['granitAcquired'] || (Module['granitAcquired'] = new Map());
  const lease = {};
  active.set(key,lease);
  queueMicrotask(() => {if (active.get(key) === lease) active.delete(key);});
});
EM_JS(int, current_canvas, (unsigned key), {
  const canvas = Module['granitCanvas'].get(key);
  return !!canvas && canvas.isConnected && Module['granitAcquired'].has(key);
});
EM_JS(void, drop_canvas, (unsigned key), {
  Module['granitCanvas'].delete(key);
});
// clang-format on
unsigned supported_sources() noexcept { return bit(surface_kind::canvas); }
caors::errc bind_target(surface_target& t, std::string_view text) noexcept {
  t.id = static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(&t));
  if (text.empty() || text.find(char{}) != text.npos ||
      !hold_canvas(t.id, text.data(), text.size()))
    return caors::errc::invalid_argument;
  auto* selector = new (std::nothrow) char[text.size() + 1];
  if (!selector) {
    drop_canvas(t.id);
    return caors::errc::out_of_memory;
  }
  std::memcpy(selector, text.data(), text.size());
  selector[text.size()] = 0;
  t.host = selector;
  return caors::errc::success;
}
void unbind_target(surface_target& t) noexcept {
  delete[] static_cast<char*>(t.host);
  drop_canvas(t.id);
}
caors::result<surface_caps> inspect_target(native_task&, const surface_target& t) noexcept {
  auto format = inspect_canvas(t.id);
  if (format <= 0)
    return caors::unexpected{
        caors::error{format ? caors::errc::unsupported : caors::errc::invalid_argument}};
  return caps_builder::make(format == 1, format == 2, false, false);
}

// 浏览器单线程。请求回调只更新稳定记录，公共结果由宿主 poll 发布。
struct native_task {
  device_desc desc{};
  presentation requested{};
  bool adapter_only{};
  WGPUInstance instance{};
  WGPUAdapter adapter{};
  WGPUDevice device{};
  WGPUQueue queue{};
  bool pending{};
  bool watching{};
  bool destroyed{};
  bool lost{};
  // 由同一显式适配器派生的请求共享。只有进入原生创建调用才消耗资格。
  std::shared_ptr<bool> consumed;
  caors::errc failure{};
  request_stage stage{request_stage::adapter};
  device_limits limits{};
  binding_limits caps;
  ~native_task() {
    if (queue)
      wgpuQueueRelease(queue);
    if (device)
      wgpuDeviceRelease(device);
    if (adapter)
      wgpuAdapterRelease(adapter);
    if (instance)
      wgpuInstanceRelease(instance);
  }
};

namespace {
void receive_adapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView,
                     void* data, void*) noexcept {
  auto& task = *static_cast<native_task*>(data);
  task.adapter = adapter;
  task.pending = false;
  if (status != WGPURequestAdapterStatus_Success || !adapter) {
    task.failure = status == WGPURequestAdapterStatus_Unavailable ? caors::errc::unsupported
                                                                  : caors::errc::backend_failure;
  }
}
void receive_device(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView, void* data,
                    void*) noexcept {
  auto& task = *static_cast<native_task*>(data);
  task.device = device;
  task.pending = false;
  if (status != WGPURequestDeviceStatus_Success || !device)
    task.failure = caors::errc::backend_failure;
}
void lost_device(WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView, void* data,
                 void*) noexcept {
  auto& task = *static_cast<native_task*>(data);
  task.watching = false;
  task.lost = reason == WGPUDeviceLostReason_Unknown;
}

progress close_task(native_task& task) noexcept {
  if (task.device && !task.destroyed) {
    task.destroyed = true;
    wgpuDeviceDestroy(task.device);
  }
  // emdawnwebgpu 的丢失事件独立于创建结果，销毁后仍须等回调解除借用。
  if (task.watching)
    return {close_blocker::callback};
  return {};
}

progress open_device(native_task& task) noexcept {
  auto desc = WGPU_DEVICE_DESCRIPTOR_INIT;
  auto required = WGPU_LIMITS_INIT;
  if (task.desc.required_limits.max_buffer_size) {
    required.maxBufferSize = task.desc.required_limits.max_buffer_size;
    desc.requiredLimits = &required;
  }
  desc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowProcessEvents;
  desc.deviceLostCallbackInfo.callback = lost_device;
  desc.deviceLostCallbackInfo.userdata1 = &task;
  auto callback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
  callback.mode = WGPUCallbackMode_AllowProcessEvents;
  callback.callback = receive_device;
  callback.userdata1 = &task;
  task.stage = request_stage::device;
  task.pending = true;
  task.watching = true;
  if (!wgpuAdapterRequestDevice(task.adapter, &desc, callback).id) {
    task.pending = false;
    task.watching = false;
    return {{}, caors::errc::backend_failure, task.stage};
  }
  return {close_blocker::callback};
}
} // namespace

native_task* prepare(device_desc desc, bool adapter_only, native_task* selected,
                     presentation requested) noexcept {
  auto* task = new (std::nothrow) native_task{};
  if (task) {
    task->desc = desc;
    task->requested = requested;
    task->adapter_only = adapter_only;
    if (adapter_only)
      task->consumed = std::make_shared<bool>(false);
    if (selected) {
      task->consumed = selected->consumed;
      task->instance = selected->instance;
      task->adapter = selected->adapter;
      wgpuInstanceAddRef(task->instance);
      wgpuAdapterAddRef(task->adapter);
      task->stage = request_stage::device;
    }
  }
  return task;
}

progress advance(native_task& task, bool closing, bool&) noexcept {
  if (task.instance)
    wgpuInstanceProcessEvents(task.instance);
  if (task.pending)
    return {close_blocker::callback};
  if (closing) {
    auto result = close_task(task);
    // 关闭和故障是独立事实。先前已交付的设备仍须报告同一轮送达的异常丢失。
    if (task.queue && task.lost) {
      result.code = caors::errc::backend_failure;
      result.lost = true;
    }
    return result;
  }
  const bool lost = std::exchange(task.lost, false);
  if (task.failure != caors::errc::success || lost) {
    return {close_blocker::cleanup,
            task.failure != caors::errc::success ? task.failure : caors::errc::backend_failure,
            task.stage,
            {},
            {},
            lost};
  }
  if (!task.instance) {
    task.instance = wgpuCreateInstance(nullptr);
    if (!task.instance)
      return {{}, caors::errc::unsupported, request_stage::instance};
    auto options = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
    auto callback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
    callback.mode = WGPUCallbackMode_AllowProcessEvents;
    callback.callback = receive_adapter;
    callback.userdata1 = &task;
    task.pending = true;
    if (!wgpuInstanceRequestAdapter(task.instance, &options, callback).id) {
      task.pending = false;
      return {{}, caors::errc::backend_failure};
    }
    return {close_blocker::callback};
  }
  if (task.queue)
    return {{}, {}, request_stage::device, task.limits};
  auto limits = WGPU_LIMITS_INIT;
  if (!task.device) {
    for (const auto& t : task.requested.targets)
      if (inspect_target(task, t).failed())
        return {{}, caors::errc::unsupported, task.stage};
    task.requested = {};
    if (wgpuAdapterGetLimits(task.adapter, &limits) != WGPUStatus_Success)
      return {{}, caors::errc::backend_failure, task.stage};
    task.limits = {limits.maxBufferSize};
    if (task.limits.max_buffer_size < task.desc.required_limits.max_buffer_size)
      return {{}, caors::errc::unsupported, task.stage, task.limits};
    if (task.adapter_only)
      return {{}, {}, task.stage, task.limits};
    if (task.consumed && std::exchange(*task.consumed, true))
      return {{},
              caors::errc::unsupported,
              request_stage::device,
              task.limits,
              request_issue::adapter_consumed};
    return open_device(task);
  }
  if (wgpuDeviceGetLimits(task.device, &limits) != WGPUStatus_Success)
    return {close_blocker::cleanup, caors::errc::backend_failure, request_stage::device};
  task.limits = {limits.maxBufferSize};
  if (task.limits.max_buffer_size < task.desc.required_limits.max_buffer_size)
    return {close_blocker::cleanup, caors::errc::unsupported, request_stage::device, task.limits};
  auto& caps = task.caps;
  for (auto& count : caps.pipeline.max_workgroups)
    count = limits.maxComputeWorkgroupsPerDimension;
  caps.groups = limits.maxBindGroups;
  caps.bindings = limits.maxBindingsPerBindGroup;
  caps.alignment[0] = limits.minUniformBufferOffsetAlignment;
  caps.alignment[1] = limits.minStorageBufferOffsetAlignment;
  caps.range[0] = limits.maxUniformBufferBindingSize;
  caps.range[1] = limits.maxStorageBufferBindingSize;
  caps.stage = {limits.maxUniformBuffersPerShaderStage, limits.maxStorageBuffersPerShaderStage,
                limits.maxSampledTexturesPerShaderStage, limits.maxSamplersPerShaderStage};
  caps.dynamic[0] = limits.maxDynamicUniformBuffersPerPipelineLayout;
  caps.dynamic[1] = limits.maxDynamicStorageBuffersPerPipelineLayout;
  task.queue = wgpuDeviceGetQueue(task.device);
  if (!task.queue)
    return {close_blocker::cleanup, caors::errc::backend_failure, request_stage::queue};
  return {{}, {}, request_stage::device, task.limits};
}

namespace {
struct web_page final : native_resource {
  WGPUBuffer handle{};
  std::unique_ptr<std::byte[]> data;
  ~web_page() override {
    if (handle)
      wgpuBufferRelease(handle);
  }
};
struct command_execution final : recorded_work {
  ~command_execution() override { retire(); }

  WGPUCommandBuffer commands{};
  WGPUCommandEncoder encoder{};
  WGPUBuffer download_buffer{};
  bool mapping{}, mapped{};
  WGPURenderPassEncoder render{};
  WGPUComputePassEncoder compute{};
  WGPUDevice device{};
  unsigned callbacks{};
  bool failed{};
  bool quiet() const noexcept override { return callbacks == 0; }
  template <class F> void checked(F action) noexcept {
    wgpuDevicePushErrorScope(device, WGPUErrorFilter_Validation);
    action();
    auto cb = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.userdata1 = this;
    cb.callback = [](WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView, void* data,
                     void*) {
      auto& self = *static_cast<command_execution*>(data);
      self.failed |= status != WGPUPopErrorScopeStatus_Success || type != WGPUErrorType_NoError;
      --self.callbacks;
    };
    ++callbacks;
    if (!wgpuDevicePopErrorScope(device, cb).id) {
      --callbacks;
      failed = true;
    }
  }
  bool stage(command_use&, const std::byte*) noexcept override;
  bool pass(pass_action, const command_use*, std::uint32_t, std::uint32_t,
            std::uint32_t) noexcept override;
  void encode(const command_use&, std::uint64_t) noexcept override;
  bool finish() noexcept override {
    if (!encoder || failed)
      return false;
    checked([&] { commands = wgpuCommandEncoderFinish(encoder, nullptr); });
    wgpuCommandEncoderRelease(std::exchange(encoder, nullptr));
    return commands && !failed;
  }
  evidence result{};
  submission_evidence start(native_task& task) noexcept override {
    if (!commands) {
      device = task.device;
      encoder = wgpuDeviceCreateCommandEncoder(device, nullptr);
      if (!encoder)
        return submission_evidence::rejected_consumed;
      commands = wgpuCommandEncoderFinish(encoder, nullptr);
      wgpuCommandEncoderRelease(std::exchange(encoder, nullptr));
      if (!commands)
        return submission_evidence::rejected_consumed;
    }
    auto callback = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
    callback.mode = WGPUCallbackMode_AllowProcessEvents;
    callback.userdata1 = this;
    callback.callback = [](WGPUQueueWorkDoneStatus status, WGPUStringView, void* data, void*) {
      auto& self = *static_cast<command_execution*>(data);
      if (status == WGPUQueueWorkDoneStatus_Success)
        self.result = {caors::errc::success, true};
      else
        self.result = {caors::errc::backend_failure, false};
    };
    checked([&] {
      // 私有页只在统一提交时写入队列，录制或拒绝不产生队列工作。
      for (auto& use : uses) {
        if (!use.slice)
          continue;
        auto& page = static_cast<web_page&>(*use.slice->page->buffer);
        wgpuQueueWriteBuffer(task.queue, page.handle, use.slice->offset,
                             page.data.get() + use.slice->offset,
                             static_cast<std::size_t>(use.size));
      }
      wgpuQueueSubmit(task.queue, 1, &commands);
    });
    if (!wgpuQueueOnSubmittedWorkDone(task.queue, callback).id)
      return submission_evidence::indeterminate;
    return submission_evidence::accepted;
  }
  evidence inspect() noexcept override {
    if (!quiet())
      return {{}, false, false, false};
    if (download_buffer && !failed && result.safe && result.outcome == caors::errc::success) {
      if (!mapping) {
        mapping = true;
        auto cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        cb.mode = WGPUCallbackMode_AllowProcessEvents;
        cb.userdata1 = this;
        cb.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void* data, void*) {
          auto& work = *static_cast<command_execution*>(data);
          if (status == WGPUMapAsyncStatus_Success) {
            work.output->copy(
                wgpuBufferGetConstMappedRange(work.download_buffer, 0, work.output->size));
            wgpuBufferUnmap(work.download_buffer);
          }
          work.mapped = true;
        };
        if (!wgpuBufferMapAsync(download_buffer, WGPUMapMode_Read, 0, output->size, cb).id)
          mapped = true;
      }
      // 队列可以先完成，映射回调仍借用命令和暂存缓冲区。
      if (!mapped)
        return {caors::errc::success, false, false, false};
    }
    auto current = result;
    if (failed)
      current.outcome = caors::errc::backend_failure;
    return current;
  }
  void retire() noexcept override {
    if (render)
      wgpuRenderPassEncoderRelease(std::exchange(render, nullptr));
    if (compute)
      wgpuComputePassEncoderRelease(std::exchange(compute, nullptr));
    if (encoder)
      wgpuCommandEncoderRelease(std::exchange(encoder, nullptr));
    // 异步验证失败后隔离相关页，已借出的切片仍独立保活至安全结束。
    if (failed)
      for (auto& use : uses)
        if (use.slice)
          use.slice->page->dedicated = true;
    uses.clear();
    if (commands)
      wgpuCommandBufferRelease(std::exchange(commands, nullptr));
  }
};
}
batch make_probe() noexcept {
  return std::unique_ptr<execution>(new (std::nothrow) command_execution);
}

namespace {
struct allocation final : native_resource {
  WGPUBuffer handle{};
  ~allocation() override {
    if (handle)
      wgpuBufferRelease(handle);
  }
};
}
namespace {
struct image_allocation final : native_resource {
  WGPUTexture handle{};
  ~image_allocation() override {
    if (handle)
      wgpuTextureRelease(handle);
  }
};
struct view_allocation final : native_resource {
  WGPUTextureView handle{};
  ~view_allocation() override {
    if (handle)
      wgpuTextureViewRelease(handle);
  }
};
template <class T, class Create>
native_resource* checked_create(native_task& task, T* out, Create create) noexcept {
  // 独立作用域包围一次创建。全部回调返回前不能发布或释放记录。
  wgpuDevicePushErrorScope(task.device, WGPUErrorFilter_Validation);
  wgpuDevicePushErrorScope(task.device, WGPUErrorFilter_OutOfMemory);
  wgpuDevicePushErrorScope(task.device, WGPUErrorFilter_Internal);
  out->handle = create();
  if (!out->handle)
    out->code = caors::errc::backend_failure;
  auto cb = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
  cb.mode = WGPUCallbackMode_AllowProcessEvents;
  cb.userdata1 = out;
  cb.callback = [](WGPUPopErrorScopeStatus status, WGPUErrorType type, WGPUStringView, void* data,
                   void*) {
    auto& value = *static_cast<T*>(data);
    if (status != WGPUPopErrorScopeStatus_Success || type != WGPUErrorType_NoError)
      value.code = type == WGPUErrorType_OutOfMemory ? caors::errc::out_of_memory
                                                     : caors::errc::backend_failure;
    --value.pending;
  };
  out->pending = 3;
  for (int i = 0; i < 3; ++i)
    if (!wgpuDevicePopErrorScope(task.device, cb).id) {
      --out->pending;
      out->code = caors::errc::backend_failure;
    }
  return out;
}

}
namespace {
WGPUTextureFormat color_format(texture_format format) noexcept {
  return format == texture_format::bgra8_unorm ? WGPUTextureFormat_BGRA8Unorm
                                               : WGPUTextureFormat_RGBA8Unorm;
}
struct canvas_chain final : native_chain {
  WGPUSurface handle{};
  unsigned key{};
  bool current() const noexcept override { return current_canvas(key); }
  acquire_error acquire(resource_record& view) noexcept override {
    using caors::errc;
    if (inspect_canvas(key) <= 0)
      return {acquire_issue::surface_lost, errc::backend_failure};
    auto image = std::unique_ptr<image_allocation>(new (std::nothrow) image_allocation);
    auto target = std::unique_ptr<view_allocation>(new (std::nothrow) view_allocation);
    if (!image || !target)
      return {acquire_issue::failed, errc::out_of_memory};
    WGPUSurfaceTexture next{};
    wgpuSurfaceGetCurrentTexture(handle, &next);
    image->handle = next.texture;
    if (next.status == WGPUSurfaceGetCurrentTextureStatus_Timeout)
      return {acquire_issue::not_ready, errc::pending};
    if (!next.texture || (next.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
                          next.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal))
      return {next.status == WGPUSurfaceGetCurrentTextureStatus_Lost ? acquire_issue::surface_lost
                                                                     : acquire_issue::outdated,
              errc::backend_failure};
    if (wgpuTextureGetWidth(next.texture) != actual.pixels.width ||
        wgpuTextureGetHeight(next.texture) != actual.pixels.height)
      return {acquire_issue::outdated, errc::backend_failure};
    target->handle = wgpuTextureCreateView(next.texture, nullptr);
    if (!target->handle)
      return {acquire_issue::failed, errc::backend_failure};
    view.native = std::move(target);
    view.parent->native = std::move(image);
    begin_canvas_use(key);
    return {};
  }
  present_receipt present() noexcept override {
    // 浏览器在事件结束后合成，无显式交换调用。
    return {present_disposition::consumed, target_state::ready, {}};
  }
  ~canvas_chain() override {
    if (handle) {
      wgpuSurfaceUnconfigure(handle);
      wgpuSurfaceRelease(handle);
    }
  }
};
}
bool presentation_busy(native_task&) noexcept { return false; }
native_chain* configure_target(native_task& task, const surface_target& t,
                               swapchain_desc desc) noexcept {
  auto* out = new (std::nothrow) canvas_chain;
  if (!out)
    return nullptr;
  out->key = t.id;
  out->actual = desc;
  auto caps = inspect_target(task, t);
  auto* selector = static_cast<const char*>(t.host);
  if (!caps.ok() || !same_canvas(t.id, selector) || !supports(caps.value(), desc)) {
    out->code = caors::errc::unsupported;
    return out;
  }
  if (!desc.pixels.width || !desc.pixels.height)
    return out;
  auto limits = WGPU_LIMITS_INIT;
  if (wgpuDeviceGetLimits(task.device, &limits) != WGPUStatus_Success ||
      desc.pixels.width > limits.maxTextureDimension2D ||
      desc.pixels.height > limits.maxTextureDimension2D) {
    out->code = caors::errc::unsupported;
    return out;
  }
  WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas{};
  canvas.chain.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector;
  canvas.selector = {selector, std::strlen(selector)};
  auto source = WGPU_SURFACE_DESCRIPTOR_INIT;
  source.nextInChain = &canvas.chain;
  auto config = WGPU_SURFACE_CONFIGURATION_INIT;
  config.device = task.device;
  config.format = color_format(desc.color.format);
  config.usage = WGPUTextureUsage_RenderAttachment;
  config.width = desc.pixels.width;
  config.height = desc.pixels.height;
  config.presentMode = WGPUPresentMode_Fifo;
  config.alphaMode = WGPUCompositeAlphaMode_Auto;
  checked_create(task, out, [&] {
    auto handle = wgpuInstanceCreateSurface(task.instance, &source);
    if (handle)
      wgpuSurfaceConfigure(handle, &config);
    return handle;
  });
  return out;
}
native_resource* create_buffer(native_task& task, buffer_desc desc,
                               memory_account& account) noexcept {
  auto* out = new (std::nothrow) allocation;
  if (!out)
    return nullptr;
  if (desc.require_mapping) {
    out->code = caors::errc::unsupported;
    return out;
  }
  if (!out->reserve(account, desc.size, desc.size)) {
    out->code = caors::errc::out_of_memory;
    return out;
  }
  auto info = WGPU_BUFFER_DESCRIPTOR_INIT;
  info.size = desc.size;
  if ((desc.usage | buffer_usage::copy_src) == desc.usage)
    info.usage |= WGPUBufferUsage_CopySrc;
  if ((desc.usage | buffer_usage::copy_dst) == desc.usage)
    info.usage |= WGPUBufferUsage_CopyDst;
  if ((desc.usage | buffer_usage::uniform) == desc.usage)
    info.usage |= WGPUBufferUsage_Uniform;
  if ((desc.usage | buffer_usage::storage) == desc.usage)
    info.usage |= WGPUBufferUsage_Storage;
  return checked_create(task, out, [&] { return wgpuDeviceCreateBuffer(task.device, &info); });
}
native_resource* create_texture(native_task& task, texture_desc d,
                                memory_account& account) noexcept {
  auto* out = new (std::nothrow) image_allocation;
  if (!out)
    return nullptr;
  auto bytes = texture_bytes(d);
  if (!bytes || !out->reserve(account, bytes, bytes)) {
    out->code = caors::errc::out_of_memory;
    return out;
  }
  auto info = WGPU_TEXTURE_DESCRIPTOR_INIT;
  info.size = {d.width, d.height, d.layers};
  info.format = color_format(d.format);
  info.mipLevelCount = d.mip_levels;
  info.dimension = WGPUTextureDimension_2D;
  auto used = [&](texture_usage u) { return (d.usage | u) == d.usage; };
  if (used(texture_usage::render_attachment))
    info.usage |= WGPUTextureUsage_RenderAttachment;
  if (used(texture_usage::sampled))
    info.usage |= WGPUTextureUsage_TextureBinding;
  if (used(texture_usage::copy_src))
    info.usage |= WGPUTextureUsage_CopySrc;
  if (used(texture_usage::copy_dst))
    info.usage |= WGPUTextureUsage_CopyDst;
  return checked_create(task, out, [&] { return wgpuDeviceCreateTexture(task.device, &info); });
}
native_resource* create_view(native_task& task, native_resource& image,
                             texture_view_desc d) noexcept {
  auto* out = new (std::nothrow) view_allocation;
  if (!out)
    return nullptr;
  auto info = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
  info.dimension =
      d.layer_count == 1 ? WGPUTextureViewDimension_2D : WGPUTextureViewDimension_2DArray;
  info.baseMipLevel = d.base_mip;
  info.mipLevelCount = d.mip_count;
  info.baseArrayLayer = d.base_layer;
  info.arrayLayerCount = d.layer_count;
  return checked_create(task, out, [&] {
    return wgpuTextureCreateView(static_cast<image_allocation&>(image).handle, &info);
  });
}

namespace {
struct sampler_allocation final : native_resource {
  WGPUSampler handle{};
  ~sampler_allocation() override {
    if (handle)
      wgpuSamplerRelease(handle);
  }
};
}
native_resource* create_sampler(native_task& task, sampler_desc d) noexcept {
  auto* out = new (std::nothrow) sampler_allocation;
  if (!out)
    return nullptr;
  auto info = WGPU_SAMPLER_DESCRIPTOR_INIT;
  constexpr WGPUAddressMode addresses[] = {WGPUAddressMode_ClampToEdge, WGPUAddressMode_Repeat,
                                           WGPUAddressMode_MirrorRepeat};
  info.addressModeU = addresses[static_cast<unsigned>(d.address_u)];
  info.addressModeV = addresses[static_cast<unsigned>(d.address_v)];
  info.addressModeW = addresses[static_cast<unsigned>(d.address_w)];
  constexpr WGPUCompareFunction comparisons[] = {
      WGPUCompareFunction_Undefined, WGPUCompareFunction_Never,        WGPUCompareFunction_Less,
      WGPUCompareFunction_Equal,     WGPUCompareFunction_LessEqual,    WGPUCompareFunction_Greater,
      WGPUCompareFunction_NotEqual,  WGPUCompareFunction_GreaterEqual, WGPUCompareFunction_Always};
  info.compare = comparisons[static_cast<unsigned>(d.compare)];
  info.minFilter =
      d.min_filter == filter_mode::linear ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
  info.magFilter =
      d.mag_filter == filter_mode::linear ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
  info.mipmapFilter = d.mip_filter == filter_mode::linear ? WGPUMipmapFilterMode_Linear
                                                          : WGPUMipmapFilterMode_Nearest;
  return checked_create(task, out, [&] { return wgpuDeviceCreateSampler(task.device, &info); });
}

namespace {
struct module_allocation final : native_resource {
  WGPUShaderModule handle{};
  ~module_allocation() override {
    if (handle)
      wgpuShaderModuleRelease(handle);
  }
};
}
shader_format shader_target() noexcept { return shader_format::wgsl; }
native_resource* create_shader(native_task& task, shader_code code) noexcept {
  auto* out = new (std::nothrow) module_allocation;
  if (!out)
    return nullptr;
  auto source = WGPU_SHADER_SOURCE_WGSL_INIT;
  source.code = {static_cast<const char*>(code.data()), static_cast<std::size_t>(code.count())};
  auto info = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  info.nextInChain = &source.chain;
  checked_create(task, out, [&] { return wgpuDeviceCreateShaderModule(task.device, &info); });
  if (!out->handle)
    return out;
  // 编译诊断和错误作用域可乱序返回，只复制首个错误位置。
  auto cb = WGPU_COMPILATION_INFO_CALLBACK_INFO_INIT;
  cb.mode = WGPUCallbackMode_AllowProcessEvents;
  cb.userdata1 = out;
  cb.callback = [](WGPUCompilationInfoRequestStatus status, const WGPUCompilationInfo* report,
                   void* data, void*) {
    auto& value = *static_cast<module_allocation*>(data);
    if (status != WGPUCompilationInfoRequestStatus_Success || !report)
      value.code = caors::errc::backend_failure;
    else
      for (std::size_t i = 0; i < report->messageCount; ++i) {
        const auto& msg = report->messages[i];
        if (msg.type != WGPUCompilationMessageType_Error)
          continue;
        value.issue = request_issue::invalid_shader;
        value.code = caors::errc::backend_failure;
        value.line = msg.lineNum;
        value.column = msg.linePos;
        break;
      }
    --value.pending;
  };
  ++out->pending;
  if (!wgpuShaderModuleGetCompilationInfo(out->handle, cb).id) {
    --out->pending;
    out->code = caors::errc::backend_failure;
  }
  return out;
}

binding_limits query_binding_limits(native_task& task) noexcept { return task.caps; }
namespace {
template <class T, auto Release> struct binding_allocation final : native_resource {
  T handle{};
  ~binding_allocation() override {
    if (handle)
      Release(handle);
  }
};
using group_layout = binding_allocation<WGPUBindGroupLayout, wgpuBindGroupLayoutRelease>;
using group_object = binding_allocation<WGPUBindGroup, wgpuBindGroupRelease>;
using pipeline_object = binding_allocation<WGPUPipelineLayout, wgpuPipelineLayoutRelease>;
WGPUBindGroupLayout get_layout(const retained& record) noexcept {
  return static_cast<group_layout&>(*record->native).handle;
}
}
native_resource* create_bindings(native_task& task, const resource_record& record) {
  auto& data = *record.bindings;
  if (record.kind == request_stage::bind_group_layout) {
    std::vector<WGPUBindGroupLayoutEntry> fields;
    for (auto& field : data.fields) {
      auto item = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
      item.binding = field.binding;
      item.visibility = static_cast<WGPUShaderStage>(field.visibility);
      if (field.kind == binding_kind::texture_2d) {
        item.texture.sampleType = WGPUTextureSampleType_Float;
        item.texture.viewDimension = WGPUTextureViewDimension_2D;
      } else if (field.kind == binding_kind::sampler)
        item.sampler.type = WGPUSamplerBindingType_Filtering;
      else {
        item.buffer.type =
            field.kind == binding_kind::uniform_buffer   ? WGPUBufferBindingType_Uniform
            : field.kind == binding_kind::storage_buffer ? WGPUBufferBindingType_Storage
                                                         : WGPUBufferBindingType_ReadOnlyStorage;
        item.buffer.hasDynamicOffset = field.dynamic;
        item.buffer.minBindingSize = field.min_size;
      }
      fields.push_back(item);
    }
    auto info = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    info.entryCount = fields.size();
    info.entries = fields.data();
    return checked_create(task, new group_layout,
                          [&] { return wgpuDeviceCreateBindGroupLayout(task.device, &info); });
  }
  if (record.kind == request_stage::pipeline_layout) {
    std::vector<WGPUBindGroupLayout> groups;
    for (auto& layout : data.dependencies)
      groups.push_back(get_layout(layout));
    auto info = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    info.bindGroupLayoutCount = groups.size();
    info.bindGroupLayouts = groups.data();
    return checked_create(task, new pipeline_object,
                          [&] { return wgpuDeviceCreatePipelineLayout(task.device, &info); });
  }
  std::vector<WGPUBindGroupEntry> entries;
  for (std::size_t i = 0; i < data.entries.size(); ++i) {
    auto& entry = data.entries[i];
    auto& obj = *data.dependencies[i];
    auto item = WGPU_BIND_GROUP_ENTRY_INIT;
    item.binding = entry.number;
    if (obj.kind == request_stage::sampler)
      item.sampler = static_cast<sampler_allocation&>(*obj.native).handle;
    else if (obj.kind == request_stage::texture_view)
      item.textureView = static_cast<view_allocation&>(*obj.native).handle;
    else {
      item.buffer = static_cast<allocation&>(*obj.native).handle;
      item.offset = entry.offset;
      item.size = entry.size;
    }
    entries.push_back(item);
  }
  auto info = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  info.layout = get_layout(record.parent);
  info.entryCount = entries.size();
  info.entries = entries.data();
  return checked_create(task, new group_object,
                        [&] { return wgpuDeviceCreateBindGroup(task.device, &info); });
}

namespace {
template <class Object, class Handle>
void pipeline_ready(WGPUCreatePipelineAsyncStatus status, Handle handle, WGPUStringView, void* data,
                    void*) {
  auto& out = *static_cast<Object*>(data);
  out.handle = handle;
  if (status != WGPUCreatePipelineAsyncStatus_Success || !handle)
    out.code = status == WGPUCreatePipelineAsyncStatus_ValidationError
                   ? caors::errc::invalid_argument
                   : caors::errc::backend_failure;
  out.pending = 0;
}
template <class Object, class Callback, class Start>
native_resource* start_pipeline(Callback callback, Start start) {
  auto* out = new Object;
  callback.mode = WGPUCallbackMode_AllowProcessEvents;
  callback.userdata1 = out;
  callback.callback = pipeline_ready<Object, decltype(out->handle)>;
  out->pending = 1;
  if (!start(callback).id) {
    out->pending = 0;
    out->code = caors::errc::backend_failure;
  }
  return out;
}
}
native_resource* create_pipeline(native_task& task, const resource_record& record,
                                 const resource_params& params) {
  const auto& deps = record.bindings->dependencies;
  auto layout = static_cast<pipeline_object&>(*deps[0]->native).handle;
  auto module = [&](unsigned i) {
    return static_cast<module_allocation&>(*deps[i]->native).handle;
  };
  WGPUStringView entry{params.entry.name.data(), params.entry.name.size()};
  if (record.kind == request_stage::compute_pipeline) {
    auto info = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    info.layout = layout;
    info.compute.module = module(1);
    info.compute.entryPoint = entry;
    using object = binding_allocation<WGPUComputePipeline, wgpuComputePipelineRelease>;
    auto callback = WGPU_CREATE_COMPUTE_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
    return start_pipeline<object>(callback, [&](auto cb) {
      return wgpuDeviceCreateComputePipelineAsync(task.device, &info, cb);
    });
  }
  auto target = WGPU_COLOR_TARGET_STATE_INIT;
  target.format = color_format(params.color);
  auto fragment = WGPU_FRAGMENT_STATE_INIT;
  fragment.module = module(2);
  fragment.entryPoint = {params.fragment.name.data(), params.fragment.name.size()};
  fragment.targetCount = 1;
  fragment.targets = &target;
  auto info = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  info.layout = layout;
  info.vertex.module = module(1);
  info.vertex.entryPoint = entry;
  info.fragment = &fragment;
  info.primitive.topology = WGPUPrimitiveTopology_TriangleList;
  using object = binding_allocation<WGPURenderPipeline, wgpuRenderPipelineRelease>;
  auto callback = WGPU_CREATE_RENDER_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
  return start_pipeline<object>(callback, [&](auto cb) {
    return wgpuDeviceCreateRenderPipelineAsync(task.device, &info, cb);
  });
}
bool command_execution::stage(command_use& use, const std::byte* input) noexcept {
  if (input) {
    stage_error = memory->upload(
        use.slice, use.size, 4,
        [&](std::uint64_t capacity, memory_account& account) -> native_resource* {
          auto page = std::unique_ptr<web_page>(new (std::nothrow) web_page);
          if (!page || capacity > SIZE_MAX || !page->charge.reserve(account, capacity * 2, 0))
            return nullptr;
          page->data.reset(new (std::nothrow) std::byte[static_cast<std::size_t>(capacity)]);
          if (!page->data)
            return nullptr;
          auto info = WGPU_BUFFER_DESCRIPTOR_INIT;
          info.size = capacity;
          info.usage = WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst;
          checked([&] { page->handle = wgpuDeviceCreateBuffer(device, &info); });
          if (!page->handle)
            page->code = caors::errc::backend_failure;
          return page.release();
        },
        [&](const upload_slice& slice) {
          auto& page = static_cast<web_page&>(*slice.page->buffer);
          use.copy_input(page.data.get() + slice.offset, input);
          if (use.kind == access_kind::upload_texture) {
            auto src = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
            src.buffer = page.handle;
            src.layout.offset = slice.offset;
            src.layout.bytesPerRow = static_cast<std::uint32_t>(use.pitch);
            src.layout.rowsPerImage = use.region.height;
            auto dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            dst.texture = static_cast<image_allocation&>(*use.target->native).handle;
            dst.mipLevel = use.region.mip;
            dst.origin = {use.region.x, use.region.y, use.region.layer};
            WGPUExtent3D extent{use.region.width, use.region.height, 1};
            checked([&] { wgpuCommandEncoderCopyBufferToTexture(encoder, &src, &dst, &extent); });
            return !failed;
          }
          auto target = static_cast<allocation&>(*use.target->native).handle;
          checked([&] {
            wgpuCommandEncoderCopyBufferToBuffer(encoder, page.handle, slice.offset, target,
                                                 use.offset, use.size);
          });
          return !failed;
        },
        2, &rejection); // CPU 副本和队列复制源各计一次。
    return stage_error == caors::errc::success;
  }
  auto* buffer = new (std::nothrow) allocation;
  if (!buffer)
    return false;
  use.staging.reset(buffer);
  if (!buffer->charge.reserve(memory->readback, use.size, use.size)) {
    stage_error = caors::errc::out_of_memory;
    return false;
  }
  checked([&] {
    auto info = WGPU_BUFFER_DESCRIPTOR_INIT;
    info.size = use.size;
    info.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    buffer->handle = wgpuDeviceCreateBuffer(device, &info);
    if (!buffer->handle) {
      failed = true;
      return;
    }
    download_buffer = buffer->handle;
    if (use.kind == access_kind::read_texture) {
      auto src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
      src.texture = static_cast<image_allocation&>(*use.target->parent->native).handle;
      src.mipLevel = use.target->view.base_mip;
      src.origin.z = use.target->view.base_layer;
      auto dst = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
      dst.buffer = buffer->handle;
      dst.layout.bytesPerRow = static_cast<std::uint32_t>(output->pitch);
      dst.layout.rowsPerImage = output->data.height;
      WGPUExtent3D extent{output->data.width, output->data.height, 1};
      wgpuCommandEncoderCopyTextureToBuffer(encoder, &src, &dst, &extent);
    } else {
      auto handle = static_cast<allocation&>(*use.target->native).handle;
      wgpuCommandEncoderCopyBufferToBuffer(encoder, handle, use.offset, buffer->handle, 0,
                                           use.size);
    }
  });
  return !failed;
}
bool command_execution::pass(pass_action action, const command_use* use, std::uint32_t x,
                             std::uint32_t y, std::uint32_t z) noexcept {
  if (failed)
    return false;
  checked([&] {
    switch (action) {
    case pass_action::clear:
    case pass_action::load: {
      auto color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
      color.view = static_cast<view_allocation&>(*use->target->native).handle;
      color.loadOp = action == pass_action::clear ? WGPULoadOp_Clear : WGPULoadOp_Load;
      color.storeOp = WGPUStoreOp_Store;
      color.clearValue = {0, 0, 0, 0};
      auto info = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
      info.colorAttachmentCount = 1;
      info.colorAttachments = &color;
      render = wgpuCommandEncoderBeginRenderPass(encoder, &info);
      failed |= !render;
      break;
    }
    case pass_action::compute:
      compute = wgpuCommandEncoderBeginComputePass(encoder, nullptr);
      failed |= !compute;
      break;
    case pass_action::draw: {
      using pipeline = binding_allocation<WGPURenderPipeline, wgpuRenderPipelineRelease>;
      wgpuRenderPassEncoderSetPipeline(render, static_cast<pipeline&>(*use->target->native).handle);
      if (render_inputs)
        wgpuRenderPassEncoderSetBindGroup(
            render, 0, static_cast<group_object&>(*render_inputs->native).handle, 0, nullptr);
      wgpuRenderPassEncoderDraw(render, x, 1, 0, 0);
      break;
    }
    case pass_action::dispatch: {
      using pipeline = binding_allocation<WGPUComputePipeline, wgpuComputePipelineRelease>;
      wgpuComputePassEncoderSetPipeline(compute,
                                        static_cast<pipeline&>(*use->target->native).handle);
      if (use->source)
        wgpuComputePassEncoderSetBindGroup(
            compute, 0, static_cast<group_object&>(*use->source->native).handle, 0, nullptr);
      wgpuComputePassEncoderDispatchWorkgroups(compute, x, y, z);
      break;
    }
    case pass_action::end:
      if (render) {
        wgpuRenderPassEncoderEnd(render);
        wgpuRenderPassEncoderRelease(std::exchange(render, nullptr));
      } else {
        wgpuComputePassEncoderEnd(compute);
        wgpuComputePassEncoderRelease(std::exchange(compute, nullptr));
      }
      break;
    }
  });
  return !failed;
}

void command_execution::encode(const command_use& use, std::uint64_t start) noexcept {
  auto handle = [](const retained& r) { return static_cast<allocation&>(*r->native).handle; };
  checked([&] {
    if (use.source)
      wgpuCommandEncoderCopyBufferToBuffer(encoder, handle(use.source), start, handle(use.target),
                                           use.offset, use.size);
    else
      wgpuCommandEncoderClearBuffer(encoder, handle(use.target), use.offset, use.size);
  });
}
std::unique_ptr<recorded_work> begin_commands(native_task& task) noexcept {
  std::unique_ptr<command_execution> work(new (std::nothrow) command_execution);
  if (!work)
    return {};
  work->device = task.device;
  work->rendering = true;
  auto limits = WGPU_LIMITS_INIT;
  if (wgpuDeviceGetLimits(task.device, &limits) != WGPUStatus_Success)
    return {};
  for (auto& n : work->max_groups)
    n = limits.maxComputeWorkgroupsPerDimension;
  work->encoder = wgpuDeviceCreateCommandEncoder(task.device, nullptr);
  if (!work->encoder)
    return {};
  return work;
}
void dispose(native_task* task) noexcept { delete task; }
} // namespace detail
} // namespace granit::gpu
