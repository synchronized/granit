// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../support/drive.h"
#include "backends/vulkan/window_chain.h"
#include "pipeline/bindings.h"
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <string_view>
#include <type_traits>

namespace granit::gpu::detail {
namespace {
// 句柄只在下方分派表内往返，不加载驱动，也不向真实设备传入合成对象。
template <class T> T token(std::uintptr_t id) {
  if constexpr (std::is_pointer_v<T>)
    return reinterpret_cast<T>(id);
  else
    return static_cast<T>(id);
}
struct driver {
  static driver& from(VkDevice d) { return *reinterpret_cast<driver*>(d); }
  static driver& from(VkQueue q) { return *reinterpret_cast<driver*>(q); }
  VkResult present_result{VK_SUCCESS}, release_result{VK_SUCCESS};
  std::array<VkResult, 3> status{VK_SUCCESS, VK_TIMEOUT, VK_TIMEOUT};
  std::array<unsigned, 3> waits{}, resets{};
  unsigned acquire_count{}, khr{}, ext{}, present_count{}, destroyed{};
  std::uint32_t next{};
  bool valid{true};
  std::atomic<unsigned> idle_calls{};
  VkResult idle_status{VK_SUCCESS};
  VkFence proof{};
  VkSemaphore signal{};
  native_task task{};
  std::unique_ptr<window_chain> generation;

  static VKAPI_ATTR VkResult VKAPI_CALL acquire(VkDevice d, VkSwapchainKHR, std::uint64_t timeout,
                                                VkSemaphore sem, VkFence fence,
                                                std::uint32_t* index) {
    auto& s = from(d);
    s.valid &= timeout == 0 && !sem && fence == s.generation->available;
    ++s.acquire_count;
    *index = s.next;
    return VK_SUCCESS;
  }
  static VKAPI_ATTR VkResult VKAPI_CALL wait(VkDevice d, std::uint32_t count, const VkFence* fences,
                                             VkBool32 all, std::uint64_t timeout) {
    auto& s = from(d);
    s.valid &= count == 1 && all == VK_TRUE && timeout == 0;
    for (unsigned i = 0; i < s.status.size(); ++i)
      if (*fences == token<VkFence>(i + 1)) {
        ++s.waits[i];
        return s.status[i];
      }
    return VK_ERROR_UNKNOWN;
  }
  static VKAPI_ATTR VkResult VKAPI_CALL reset(VkDevice d, std::uint32_t count,
                                              const VkFence* fences) {
    auto& s = from(d);
    s.valid &= count == 1;
    for (unsigned i = 0; i < s.status.size(); ++i)
      if (*fences == token<VkFence>(i + 1)) {
        ++s.resets[i];
        if (i)
          s.status[i] = VK_TIMEOUT;
        return VK_SUCCESS;
      }
    return VK_ERROR_UNKNOWN;
  }
  static VKAPI_ATTR VkResult VKAPI_CALL present(VkQueue q, const VkPresentInfoKHR* info) {
    auto& s = from(q);
    ++s.present_count;
    s.valid &= info->swapchainCount == 1 && *info->pSwapchains == s.generation->handle &&
               *info->pImageIndices == s.next && info->waitSemaphoreCount == 1;
    s.signal = *info->pWaitSemaphores;
    auto* p = static_cast<const VkSwapchainPresentFenceInfoKHR*>(info->pNext);
    if (p) {
      s.valid &=
          p->sType == VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR && p->swapchainCount == 1;
      s.proof = *p->pFences;
    }
    return s.present_result;
  }
  template <bool khr_path>
  static VKAPI_ATTR VkResult VKAPI_CALL release(VkDevice d,
                                                const VkReleaseSwapchainImagesInfoKHR* info) {
    auto& s = from(d);
    ++(khr_path ? s.khr : s.ext);
    s.valid &= info->sType == VK_STRUCTURE_TYPE_RELEASE_SWAPCHAIN_IMAGES_INFO_KHR &&
               info->swapchain == s.generation->handle && info->imageIndexCount == 1 &&
               *info->pImageIndices == s.next;
    return s.release_result;
  }
  static VKAPI_ATTR VkResult VKAPI_CALL create_view(VkDevice, const VkImageViewCreateInfo*,
                                                    const VkAllocationCallbacks*,
                                                    VkImageView* view) {
    *view = token<VkImageView>(1);
    return VK_SUCCESS;
  }
  static VKAPI_ATTR VkResult VKAPI_CALL wait_idle(VkQueue q) {
    auto& s = from(q);
    ++s.idle_calls;
    return s.idle_status;
  }
  static VKAPI_ATTR void VKAPI_CALL destroy_device(VkDevice, const VkAllocationCallbacks*) {}
  static VKAPI_ATTR void VKAPI_CALL destroy_chain(VkDevice d, VkSwapchainKHR,
                                                  const VkAllocationCallbacks*) {
    ++from(d).destroyed;
  }
  template <class T>
  static VKAPI_ATTR void VKAPI_CALL destroy(VkDevice, T, const VkAllocationCallbacks*) {}

  driver() {
    task.selected = std::make_shared<selection>();
    task.device = reinterpret_cast<VkDevice>(this);
    task.queue = reinterpret_cast<VkQueue>(this);
    task.maintenance = true;
    auto& f = task.functions;
    f.vkDestroyDevice = destroy_device;
    f.vkQueueWaitIdle = wait_idle;
    f.vkDestroyFence = destroy<VkFence>;
    f.vkDestroySemaphore = destroy<VkSemaphore>;
    f.vkDestroySwapchainKHR = destroy_chain;
    f.vkAcquireNextImageKHR = acquire;
    f.vkWaitForFences = wait;
    f.vkResetFences = reset;
    f.vkQueuePresentKHR = present;
    f.vkReleaseSwapchainImagesKHR = release<true>;
    f.vkReleaseSwapchainImagesEXT = release<false>;
    f.vkCreateImageView = create_view;
    f.vkDestroyImageView = destroy<VkImageView>;
    generation = std::make_unique<window_chain>(task);
    generation->available = token<VkFence>(1);
    generation->handle = token<VkSwapchainKHR>(1);
    for (unsigned i = 0; i < 2; ++i)
      generation->images.push_back(
          {token<VkImage>(i + 1), token<VkSemaphore>(i + 1), token<VkFence>(i + 2)});
  }
  acquire_error take(unsigned i) {
    next = i;
    resource_record view;
    view.parent = std::make_shared<resource_record>();
    view.view = {0, 1, 0, 1};
    return generation->acquire(view);
  }
};

struct device_probe {
  std::vector<const char*> names;
  bool feature{}, queried{}, enabled{}, draw_parameters{};
  std::vector<std::string_view> requested;

  static device_probe& from(VkPhysicalDevice physical) {
    return *reinterpret_cast<device_probe*>(physical);
  }
  static VKAPI_ATTR VkResult VKAPI_CALL enumerate(VkPhysicalDevice physical, const char*,
                                                  std::uint32_t* n, VkExtensionProperties* out) {
    const auto& list = from(physical).names;
    *n = static_cast<std::uint32_t>(list.size());
    if (out)
      for (auto name : list)
        std::memcpy((out++)->extensionName, name, std::strlen(name) + 1);
    return VK_SUCCESS;
  }
  static VKAPI_ATTR void VKAPI_CALL features(VkPhysicalDevice physical,
                                             VkPhysicalDeviceFeatures2* f) {
    auto& p = from(physical);
    auto* draw = static_cast<VkPhysicalDeviceShaderDrawParametersFeatures*>(f->pNext);
    REQUIRE(draw->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES);
    draw->shaderDrawParameters = p.draw_parameters;
    auto* dynamic = static_cast<VkPhysicalDeviceDynamicRenderingFeatures*>(draw->pNext);
    REQUIRE(dynamic->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES);
    dynamic->dynamicRendering = VK_TRUE;
    if (auto* extra =
            static_cast<VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR*>(dynamic->pNext)) {
      p.queried =
          extra->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR;
      extra->swapchainMaintenance1 = p.feature;
    }
  }
  static VKAPI_ATTR VkResult VKAPI_CALL create(VkPhysicalDevice physical,
                                               const VkDeviceCreateInfo* info,
                                               const VkAllocationCallbacks*, VkDevice* device) {
    auto& p = from(physical);
    auto* draw = static_cast<const VkPhysicalDeviceShaderDrawParametersFeatures*>(info->pNext);
    if (draw->sType != VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES ||
        draw->shaderDrawParameters != (p.draw_parameters ? VK_TRUE : VK_FALSE))
      return VK_ERROR_FEATURE_NOT_PRESENT;
    auto* dynamic = static_cast<const VkPhysicalDeviceDynamicRenderingFeatures*>(draw->pNext);
    auto* extra =
        static_cast<const VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR*>(dynamic->pNext);
    if (extra && !extra->swapchainMaintenance1)
      return VK_ERROR_FEATURE_NOT_PRESENT;
    p.enabled = extra != nullptr;
    for (std::uint32_t i = 0; i < info->enabledExtensionCount; ++i)
      p.requested.emplace_back(info->ppEnabledExtensionNames[i]);
    *device = token<VkDevice>(1);
    return VK_SUCCESS;
  }
};

TEST_CASE("交换链增强路径只启用配对且特性可用的扩展") {
  constexpr auto base = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
  constexpr auto khr = VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
  constexpr auto ext = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
  const bool khr_surface = GENERATE(false, true);
  const bool ext_surface = GENERATE(false, true);
  const bool khr_device = GENERATE(false, true);
  const bool ext_device = GENERATE(false, true);
  const bool feature = GENERATE(false, true);
  CAPTURE(khr_surface, ext_surface, khr_device, ext_device, feature);
  device_probe p;
  p.feature = feature;
  p.draw_parameters = GENERATE(false, true);
  if (khr_device)
    p.names.push_back(khr);
  if (ext_device)
    p.names.push_back(ext);
  driver s;
  auto& gpu = *s.task.selected;
  gpu.physical = reinterpret_cast<VkPhysicalDevice>(&p);
  gpu.functions.vkEnumerateDeviceExtensionProperties = device_probe::enumerate;
  gpu.functions.vkGetPhysicalDeviceFeatures2 = device_probe::features;
  gpu.functions.vkCreateDevice = device_probe::create;
  gpu.khr_surface = khr_surface;
  gpu.ext_surface = ext_surface;
  REQUIRE_FALSE(gpu.can_swap());
  p.names.push_back(base);
  gpu.swapchain = gpu.can_swap();
  REQUIRE(gpu.swapchain);
  VkDevice created{};
  REQUIRE(s.task.create_device(created) == VK_SUCCESS);
  const bool use_khr = khr_surface && khr_device;
  const bool paired = use_khr || (ext_surface && ext_device);
  const bool enhanced = paired && feature;
  CHECK(p.queried == paired);
  CHECK(p.enabled == enhanced);
  CHECK(s.task.maintenance == enhanced);
  CHECK(s.task.rendering);
  CHECK(s.task.draw_parameters == p.draw_parameters);
  REQUIRE(p.requested.size() == (enhanced ? 2u : 1u));
  CHECK(p.requested.front() == base);
  if (enhanced)
    CHECK(p.requested.back() == (use_khr ? khr : ext));
  REQUIRE(s.take(0).reason.ok());
  REQUIRE(s.generation->retire());
  CHECK(s.khr == unsigned(enhanced && use_khr));
  CHECK(s.ext == unsigned(enhanced && !use_khr));
  CHECK(s.valid);
}

TEST_CASE("末帧关闭分开等待两张图像的呈现 Fence，不需要再取得图像") {
  driver s;
  auto& c = *s.generation;
  for (unsigned i = 0; i < 2; ++i) {
    REQUIRE(s.take(i).reason.ok());
    REQUIRE(c.present().disposition == present_disposition::queued);
    CHECK(s.signal == c.images[i].rendered);
    CHECK(s.proof == c.images[i].presented);
  }
  CHECK_FALSE(c.retire());
  s.status[1] = VK_SUCCESS;
  CHECK_FALSE(c.retire());
  CHECK(s.destroyed == 0);
  s.status[2] = VK_SUCCESS;
  REQUIRE(c.retire());
  CHECK(s.waits[1] == 2);
  CHECK(s.waits[2] == 2);
  CHECK(s.acquire_count == 2);
  CHECK(s.khr + s.ext == 0);
  CHECK(s.valid);
  s.generation.reset();
  CHECK(s.destroyed == 1);
}

TEST_CASE("同一图像再次取得时须等两种 Fence，就绪后只重置一次") {
  driver s;
  auto& c = *s.generation;
  REQUIRE(s.take(1).reason.ok());
  REQUIRE(c.present().error.ok());
  s.status[0] = VK_TIMEOUT;
  CHECK(s.take(1).issue == acquire_issue::not_ready);
  CHECK(s.waits[2] == 0);
  s.status[0] = VK_SUCCESS;
  CHECK(s.take(1).issue == acquire_issue::not_ready);
  CHECK(s.resets[2] == 0);
  s.status[2] = VK_SUCCESS;
  REQUIRE(s.take(1).reason.ok());
  CHECK(s.acquire_count == 2);
  CHECK(s.resets[2] == 1);
  REQUIRE(c.present().error.ok());
  CHECK_FALSE(c.retire());
  s.status[2] = VK_SUCCESS;
  CHECK(c.retire());
  CHECK(s.valid);
}

TEST_CASE("取消取得后按扩展归还，不能代替上一图像的呈现完成") {
  for (bool khr : {false, true}) {
    driver s;
    s.task.khr_release = khr;
    auto& c = *s.generation;
    REQUIRE(s.take(0).reason.ok());
    REQUIRE(c.present().error.ok());
    s.status[0] = VK_TIMEOUT;
    REQUIRE(s.take(1).issue == acquire_issue::not_ready);
    CHECK_FALSE(c.retire());
    CHECK(s.ext + s.khr == 0);
    s.status[0] = VK_SUCCESS;
    CHECK_FALSE(c.retire());
    s.status[1] = VK_SUCCESS;
    CHECK(c.retire());
    CHECK(s.khr == (khr ? 1u : 0u));
    CHECK(s.ext == (khr ? 0u : 1u));
    CHECK(s.present_count == 1);
    CHECK(s.valid);
  }
}

TEST_CASE("呈现内存不足保留资格，重试入队后即使目标失效也必须等待") {
  for (auto result : {VK_ERROR_OUT_OF_DATE_KHR, VK_SUBOPTIMAL_KHR, VK_ERROR_SURFACE_LOST_KHR}) {
    driver s;
    auto& c = *s.generation;
    REQUIRE(s.take(0).reason.ok());
    s.present_result = VK_ERROR_OUT_OF_HOST_MEMORY;
    CHECK(c.present().disposition == present_disposition::retained);
    CHECK(c.held);
    CHECK_FALSE(c.images[0].pending);
    s.present_result = result;
    auto receipt = c.present();
    REQUIRE(receipt.disposition == present_disposition::queued);
    CHECK(receipt.state ==
          (result == VK_ERROR_SURFACE_LOST_KHR ? target_state::lost : target_state::outdated));
    CHECK_FALSE(c.retire());
    CHECK(s.ext + s.khr == 0);
    s.status[1] = VK_SUCCESS;
    CHECK(c.retire());
    CHECK(s.idle_calls.load() == 0);
    CHECK(s.valid);
  }
}

TEST_CASE("显式归还失败不得销毁交换链，等待出错不得冒充完成") {
  driver s;
  auto& c = *s.generation;
  REQUIRE(s.take(0).reason.ok());
  REQUIRE(c.present().error.ok());
  REQUIRE(s.take(1).reason.ok());
  s.release_result = VK_ERROR_OUT_OF_HOST_MEMORY;
  CHECK_FALSE(c.retire());
  CHECK(c.held);
  CHECK(c.code == caors::errc::backend_failure);
  s.release_result = VK_SUCCESS;
  s.status[1] = VK_ERROR_OUT_OF_HOST_MEMORY;
  CHECK_FALSE(c.retire());
  CHECK_FALSE(c.held);
  CHECK(c.images[0].pending);
  CHECK(s.destroyed == 0);
  s.status[1] = VK_SUCCESS;
  CHECK(c.retire());
  CHECK(s.ext == 2);
  CHECK(s.valid);
}

TEST_CASE("一张图像等待返回设备丢失时保留其他未完成的呈现") {
  driver s;
  auto& c = *s.generation;
  for (unsigned i = 0; i < 2; ++i) {
    REQUIRE(s.take(i).reason.ok());
    REQUIRE(c.present().error.ok());
  }
  s.status[1] = VK_ERROR_DEVICE_LOST;
  CHECK_FALSE(c.retire());
  CHECK(c.lost);
  CHECK(c.images[1].pending);
  s.status[2] = VK_ERROR_DEVICE_LOST;
  CHECK(c.retire());
  CHECK(c.lost);
  CHECK(s.waits[1] == 1);
  CHECK(s.waits[2] == 2);
  CHECK(s.valid);
}

TEST_CASE("基础路径等待故障不能冒充安全，设备丢失保留故障标志") {
  for (auto status : {VK_ERROR_OUT_OF_HOST_MEMORY, VK_ERROR_DEVICE_LOST}) {
    driver s;
    s.task.maintenance = false;
    s.idle_status = status;
    auto& c = *s.generation;
    REQUIRE(s.take(0).reason.ok());
    REQUIRE(c.present().error.ok());
    CHECK_FALSE(c.retire());
    auto advance = [&] {
      auto retired = c.retire();
      if (!s.task.waiting_queue)
        CHECK(retired == (status == VK_ERROR_DEVICE_LOST));
      return !s.task.waiting_queue;
    };
    REQUIRE(granit::test::drive(advance, std::chrono::seconds(5)));
    CHECK(c.lost == (status == VK_ERROR_DEVICE_LOST));
    if (!c.lost) {
      CHECK_FALSE(c.retire());
      CHECK(c.code == caors::errc::backend_failure);
    }
    CHECK(s.idle_calls.load() == 1);
  }
}

TEST_CASE("基础路径仅在提交过呈现的旧代退出时等待呈现队列") {
  for (bool queued : {false, true}) {
    driver s;
    s.task.maintenance = false;
    auto& c = *s.generation;
    REQUIRE(s.take(0).reason.ok());
    if (queued) {
      REQUIRE(c.present().error.ok());
      CHECK_FALSE(s.proof);
      CHECK(s.idle_calls.load() == 0);
      CHECK_FALSE(c.retire());
      CHECK(s.task.waiting_queue);
      REQUIRE(granit::test::drive([&] { return c.retire(); }, std::chrono::seconds(5)));
      CHECK_FALSE(s.task.waiting_queue);
      CHECK(s.idle_calls.load() == 1);
    } else {
      CHECK(c.retire());
      CHECK(s.idle_calls.load() == 0);
    }
    CHECK(s.ext + s.khr == 0);
    CHECK(s.valid);
  }
}
} // namespace
} // namespace granit::gpu::detail
