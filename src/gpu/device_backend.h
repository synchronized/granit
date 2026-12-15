// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <granit/gpu/device.h>

namespace granit::gpu::detail {

// 任务由实例持有至后端确认回调已结束。只有宿主线程访问这一层。
struct native_task;
struct native_buffer {
  virtual ~native_buffer() = default;
  caors::errc code{};
  unsigned pending{};
  bool lost{};
};
native_buffer* create_buffer(native_task&, buffer_desc) noexcept;
struct progress {
  close_blocker waiting{};
  caors::errc code{};
  request_stage stage{request_stage::adapter};
  device_limits limits{};
  request_issue issue{};
  bool lost{};
};

// selected 仅在调用内借用。任务必须自行持有所需的适配器依赖。
native_task* prepare(device_desc desc, bool adapter_only, native_task* selected) noexcept;
progress advance(native_task& task, bool closing, bool& initializing) noexcept;
void dispose(native_task* task) noexcept;

} // namespace granit::gpu::detail
