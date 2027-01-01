// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "memory/memory.h"
#include "presentation/surface.h"
#include <memory>

namespace granit::gpu::detail {

// 任务由实例持有至后端确认回调已结束。只有宿主线程访问这一层。
struct native_task;
unsigned supported_sources() noexcept;
caors::errc bind_target(surface_target&) noexcept;
void unbind_target(surface_target&) noexcept;
caors::result<surface_caps> inspect_target(native_task&, const surface_target&) noexcept;
struct native_resource {
  bool named{};
  map_access direct{};
  virtual caors::errc begin_map(std::byte*&) noexcept { return caors::errc::unsupported; }
  virtual caors::errc end_map(bool) noexcept { return caors::errc::unsupported; }
  allocation_charge charge;
  std::uint64_t budget_required{}, budget_available{};
  bool reserve(memory_account& account, std::uint64_t bytes, std::uint64_t payload) noexcept {
    std::uint64_t remaining{};
    if (charge.reserve(account, bytes, payload, &remaining))
      return true;
    code = caors::errc::out_of_memory;
    issue = request_issue::budget_limit;
    budget_required = bytes;
    budget_available = remaining;
    return false;
  }
  virtual ~native_resource() = default;
  caors::errc code{};
  request_issue issue{};
  std::uint64_t line{}, column{};
  unsigned pending{};
  bool lost{};
};
// 一代配置的原生对象。回调或工作线程退出后才可销毁。
struct resource_record;
void name_object(native_task&, resource_record&, const char*) noexcept;
bool presentation_busy(native_task&) noexcept;
struct native_chain : native_resource {
  // 仅在后端独立维护每张图像的呈现同步时允许交叠保活。
  bool overlap_presented_views{};
  swapchain_desc actual{};
  virtual bool complete() noexcept { return !pending; }
  virtual acquire_error acquire(resource_record&) noexcept = 0;
  virtual bool current() const noexcept { return true; }
  virtual present_receipt present() noexcept = 0;
  virtual bool retire() noexcept { return true; }
};
native_chain* configure_target(native_task&, const surface_target&, swapchain_desc) noexcept;
native_resource* create_buffer(native_task&, buffer_desc, memory_account&) noexcept;
inline bool meets_limits(device_limits have, device_limits need) noexcept {
  return have.max_buffer_size >= need.max_buffer_size &&
         have.max_texture_dimension_2d >= need.max_texture_dimension_2d &&
         have.max_texture_array_layers >= need.max_texture_array_layers;
}
texture_format_caps format_caps(native_task&, texture_format) noexcept;
caors::errc check_image(native_task&, texture_desc) noexcept;
native_resource* create_texture(native_task&, texture_desc, memory_account&) noexcept;
native_resource* create_view(native_task&, native_resource&, texture_view_desc) noexcept;
native_resource* create_sampler(native_task&, sampler_desc) noexcept;
caors::errc import_driver_cache(native_task&, std::span<const std::byte>) noexcept;
caors::result<caors::byte_buffer> export_driver_cache(native_task&) noexcept;
struct shader_format_ops;
const shader_format_ops& target_shader_ops() noexcept;
// 代码由模块记录持有，直到返回的原生资源完成析构。
native_resource* create_shader(native_task&, shader_code) noexcept;
struct progress {
  close_blocker waiting{};
  caors::errc code{};
  request_stage stage{request_stage::adapter};
  device_limits limits{};
  request_issue issue{};
  bool lost{};
};

// 只在设备线程使用。各设备共享实例的通知计数，未排空便放弃实例时先断开宿主。
struct progress_channel {
  progress_callback callback;
  std::size_t pending{};
  void complete() noexcept {
    --pending;
    if (callback.wake)
      callback.wake(callback.context);
  }
};

// selected 仅在调用内借用。任务必须自行持有所需的适配器依赖。
native_task* prepare(device_desc desc, bool adapter_only, native_task* selected, presentation,
                     const std::shared_ptr<progress_channel>&) noexcept;
progress advance(native_task& task, bool closing, bool& initializing) noexcept;
void dispose(native_task* task) noexcept;

} // namespace granit::gpu::detail
