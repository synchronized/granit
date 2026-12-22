// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include "surface.h"
#include <caors/containers/vector.h>

namespace granit::gpu::detail {
// 一代交换链独占取得与呈现同步对象。销毁前由设备线程完成退休。
struct window_chain final : native_chain {
  native_task& task;
  probe_surface surface;
  VkSwapchainKHR handle{};
  std::thread worker;
  std::atomic<bool> done{};
  struct slot {
    VkImage image{};
    VkSemaphore rendered{};
    VkFence presented{};
    bool pending{};
  };
  caors::vector<slot> images;
  VkFence available{};
  std::uint32_t index{};
  bool held{}, suboptimal{}, queued{}, unknown{};
  std::thread idle;
  std::atomic<bool> finished{};
  VkResult idle_result{};
  acquire_error acquire(resource_record&) noexcept override;
  present_receipt present() noexcept override;
  bool retire() noexcept override;
  explicit window_chain(native_task& owner) : task(owner), surface{*owner.selected} {}
  ~window_chain() override {
    auto& api = task.functions;
    for (auto& entry : images) {
      if (entry.rendered)
        api.vkDestroySemaphore(task.device, entry.rendered, nullptr);
      if (entry.presented)
        api.vkDestroyFence(task.device, entry.presented, nullptr);
    }
    if (available)
      api.vkDestroyFence(task.device, available, nullptr);
    if (handle)
      task.functions.vkDestroySwapchainKHR(task.device, handle, nullptr);
  }
  bool complete() noexcept override {
    if (!done.load(std::memory_order_acquire))
      return false;
    if (worker.joinable())
      worker.join();
    return true;
  }
  caors::errc open(const surface_target& t);
};
} // namespace granit::gpu::detail
