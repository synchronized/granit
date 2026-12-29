// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "pipeline/bindings.h"
#include <granit/gpu/backend.h>

#include <caors/platform/config.h>
#include <cstring>
#include <memory>
#include <new>
#include <webgpu/webgpu.h>

static_assert(CAORS_PLATFORM_WEB && !caors::config::has_background_threads,
              "WebGPU 当前按 Web 单线程事件循环推进");

namespace granit::gpu::detail {

// 只有无需在回调内再次调用 WebGPU 的操作可以主动唤醒。
// 在提交前计数，覆盖同步完成。登记失败时由调用方撤销计数。
template <class Callback> void arm_callback(Callback& cb, progress_channel* channel) noexcept {
  cb.mode = channel ? WGPUCallbackMode_AllowSpontaneous : WGPUCallbackMode_AllowProcessEvents;
  cb.userdata2 = channel;
  if (channel)
    ++channel->pending;
}
inline void signal_callback(void* context) noexcept {
  if (auto* channel = static_cast<progress_channel*>(context))
    channel->complete();
}

// 浏览器单线程。请求回调只更新稳定记录，公共结果由宿主 poll 发布。
struct native_task {
  std::shared_ptr<progress_channel> channel;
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

} // namespace granit::gpu::detail
