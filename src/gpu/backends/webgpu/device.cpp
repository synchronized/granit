// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "device.h"

namespace granit::gpu {
backend compiled_backend() noexcept { return backend::webgpu; }
} // namespace granit::gpu

namespace granit::gpu::detail {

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
  WGPUFeatureName features[4]{};
  for (auto f : {WGPUFeatureName_TextureCompressionBC, WGPUFeatureName_TextureCompressionASTC,
                 WGPUFeatureName_TextureCompressionETC2})
    if (wgpuAdapterHasFeature(task.adapter, f))
      features[desc.requiredFeatureCount++] = f;
#if GRANIT_ENABLE_GPU_PROFILING
  constexpr auto feature = WGPUFeatureName_TimestampQuery;
  if (task.desc.request_timestamps && wgpuAdapterHasFeature(task.adapter, feature))
    features[desc.requiredFeatureCount++] = feature;
#endif
  desc.requiredFeatures = features;
  auto required = WGPU_LIMITS_INIT;
  if (task.desc.required_limits.max_buffer_size) {
    required.maxBufferSize = task.desc.required_limits.max_buffer_size;
    desc.requiredLimits = &required;
  }
  if (task.desc.required_limits.max_texture_dimension_2d) {
    required.maxTextureDimension2D = task.desc.required_limits.max_texture_dimension_2d;
    desc.requiredLimits = &required;
  }
  if (task.desc.required_limits.max_texture_array_layers) {
    required.maxTextureArrayLayers = task.desc.required_limits.max_texture_array_layers;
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
                     presentation requested,
                     const std::shared_ptr<progress_channel>& channel) noexcept {
  auto* task = new (std::nothrow) native_task{};
  if (task) {
    task->desc = desc;
    task->requested = requested;
    task->channel = channel;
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
    task.limits = {limits.maxBufferSize, limits.maxTextureDimension2D,
                   limits.maxTextureArrayLayers};
    if (!meets_limits(task.limits, task.desc.required_limits))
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
  task.limits = {limits.maxBufferSize, limits.maxTextureDimension2D, limits.maxTextureArrayLayers};
  if (!meets_limits(task.limits, task.desc.required_limits))
    return {close_blocker::cleanup, caors::errc::unsupported, request_stage::device, task.limits};
  auto& caps = task.caps;
  for (auto& count : caps.pipeline.max_workgroups)
    count = limits.maxComputeWorkgroupsPerDimension;
  caps.groups = limits.maxBindGroups;
  caps.pipeline.depth_bias_clamp = true;
  caps.pipeline.max_bind_groups = caps.groups;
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
void dispose(native_task* task) noexcept { delete task; }

} // namespace granit::gpu::detail
