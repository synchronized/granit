// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "memory.h"

namespace granit::gpu::detail {

// 任务由实例持有至后端确认回调已结束。只有宿主线程访问这一层。
struct native_task;
inline bool supports(const surface_caps& caps, swapchain_desc desc) noexcept {
  for (auto color : caps.formats()) {
    if (color.format != desc.color.format || color.space != desc.color.space)
      continue;
    for (auto mode : caps.modes())
      if (mode == desc.mode)
        return true;
  }
  return false;
}
struct caps_builder {
  static surface_caps make(bool rgba, bool bgra, bool mailbox, bool immediate) noexcept {
    return surface_caps(rgba, bgra, mailbox, immediate);
  }
};
struct surface_target {
  surface_kind kind{};
  void* host{};
  void* window{};
  std::uint32_t id{};
};
struct presentation {
  unsigned kinds{};
  std::span<const surface_target> targets{};
};
constexpr unsigned bit(surface_kind k) noexcept { return 1u << static_cast<unsigned>(k); }
unsigned supported_sources() noexcept;
caors::errc bind_target(surface_target&, std::string_view) noexcept;
void unbind_target(surface_target&) noexcept;
caors::result<surface_caps> inspect_target(native_task&, const surface_target&) noexcept;
struct native_resource {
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
bool presentation_busy(native_task&) noexcept;
struct native_chain : native_resource {
  swapchain_desc actual{};
  virtual bool complete() noexcept { return !pending; }
  virtual acquire_error acquire(resource_record&) noexcept = 0;
  virtual bool current() const noexcept { return true; }
  virtual present_receipt present() noexcept = 0;
  virtual bool retire() noexcept { return true; }
};
native_chain* configure_target(native_task&, const surface_target&, swapchain_desc) noexcept;
native_resource* create_buffer(native_task&, buffer_desc, memory_account&) noexcept;
native_resource* create_texture(native_task&, texture_desc, memory_account&) noexcept;
native_resource* create_view(native_task&, native_resource&, texture_view_desc) noexcept;
native_resource* create_sampler(native_task&, sampler_desc) noexcept;
shader_format shader_target() noexcept;
native_resource* create_shader(native_task&, shader_code) noexcept;
struct progress {
  close_blocker waiting{};
  caors::errc code{};
  request_stage stage{request_stage::adapter};
  device_limits limits{};
  request_issue issue{};
  bool lost{};
};

// selected 仅在调用内借用。任务必须自行持有所需的适配器依赖。
native_task* prepare(device_desc desc, bool adapter_only, native_task* selected,
                     presentation) noexcept;
progress advance(native_task& task, bool closing, bool& initializing) noexcept;
void dispose(native_task* task) noexcept;

} // namespace granit::gpu::detail
