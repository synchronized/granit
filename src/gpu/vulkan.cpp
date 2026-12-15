// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "timeline.h"
#include <granit/gpu/backend.h>

#define VOLK_NAMESPACE
#define VOLK_IMPLEMENTATION
#include <volk.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

static_assert(VK_HEADER_VERSION == 350 && VOLK_HEADER_VERSION == VK_HEADER_VERSION);

namespace granit::gpu {
backend compiled_backend() noexcept { return backend::vulkan; }

namespace detail {
namespace {
struct selection {
  VkInstance instance{};
  VolkInstanceTable functions{};
  VkPhysicalDevice physical{};
  std::uint32_t family{};
  device_limits limits{};

  ~selection() {
    if (instance)
      functions.vkDestroyInstance(instance, nullptr);
  }
};

// Volk 载入实例表时还会更新全局 vkGetDeviceProcAddr，必须一起串行化。
std::mutex dispatch_lock;

progress choose(selection& out, device_desc desc) {
  static const auto initialized = volkInitialize();
  if (initialized != VK_SUCCESS || volkGetInstanceVersion() < VK_API_VERSION_1_3)
    return {{}, caors::errc::unsupported, request_stage::instance};
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  info.pApplicationInfo = &app;
  VkInstance instance{};
  if (vkCreateInstance(&info, nullptr, &instance) != VK_SUCCESS)
    return {{}, caors::errc::backend_failure, request_stage::instance};
  auto& api = out.functions;
  {
    std::lock_guard guard(dispatch_lock);
    volkLoadInstanceTable(&api, instance);
  }
  out.instance = instance;
  std::uint32_t count{};
  if (api.vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS)
    return {{}, caors::errc::backend_failure};
  if (!count)
    return {{}, caors::errc::unsupported};
  std::vector<VkPhysicalDevice> hardware(count);
  if (api.vkEnumeratePhysicalDevices(instance, &count, hardware.data()) != VK_SUCCESS)
    return {{}, caors::errc::backend_failure};
  hardware.resize(count);
  device_limits best{};
  for (auto physical : hardware) {
    VkPhysicalDeviceProperties base{};
    api.vkGetPhysicalDeviceProperties(physical, &base);
    if (base.apiVersion < VK_API_VERSION_1_3)
      continue;
    VkPhysicalDeviceMaintenance4Properties size{};
    size.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_PROPERTIES;
    VkPhysicalDeviceProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    props.pNext = &size;
    api.vkGetPhysicalDeviceProperties2(physical, &props);
    api.vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    api.vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
    constexpr VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    for (std::uint32_t i = 0; i < count; ++i) {
      if (!families[i].queueCount || (families[i].queueFlags & required) != required)
        continue;
      if (size.maxBufferSize > best.max_buffer_size)
        best.max_buffer_size = size.maxBufferSize;
      if (size.maxBufferSize < desc.required_limits.max_buffer_size)
        continue;
      out.family = i;
      out.physical = physical;
      out.limits = {size.maxBufferSize};
      return {{}, {}, request_stage::adapter, out.limits};
    }
  }
  return {{}, caors::errc::unsupported, request_stage::adapter, best};
}
} // namespace

struct native_task {
  device_desc desc;
  bool adapter_only;
  std::shared_ptr<selection> selected;
  VkDevice device{};
  VkQueue queue{};
  VolkDeviceTable functions{};
  std::thread worker;
  std::atomic<bool> done{};
  progress result{};
  ~native_task() {
    if (device)
      functions.vkDestroyDevice(device, nullptr);
  }

  progress initialize() {
    if (!selected) {
      selected = std::make_shared<selection>();
      return choose(*selected, desc);
    }
    auto& gpu = *selected;
    if (gpu.limits.max_buffer_size < desc.required_limits.max_buffer_size)
      return {{}, caors::errc::unsupported, request_stage::device, gpu.limits};
    constexpr float priority = 1.0f;
    VkDeviceQueueCreateInfo family{};
    family.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    family.queueFamilyIndex = gpu.family;
    family.queueCount = 1;
    family.pQueuePriorities = &priority;
    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &family;
    VkDevice created{};
    if (gpu.functions.vkCreateDevice(gpu.physical, &info, nullptr, &created) != VK_SUCCESS)
      return {{}, caors::errc::backend_failure, request_stage::device};
    {
      std::lock_guard guard(dispatch_lock);
      // 选回此实例的分派入口，不能借用其他并发探测留下的全局值。
      volk::vkGetDeviceProcAddr = gpu.functions.vkGetDeviceProcAddr;
      volkLoadDeviceTable(&functions, created);
    }
    device = created;
    functions.vkGetDeviceQueue(device, gpu.family, 0, &queue);
    if (!queue)
      return {{}, caors::errc::backend_failure, request_stage::queue};
    return {{}, {}, request_stage::device, gpu.limits};
  }
};

native_task* prepare(device_desc desc, bool adapter_only, native_task* selected) noexcept {
  auto* task = new (std::nothrow) native_task{};
  if (task) {
    task->desc = desc;
    task->adapter_only = adapter_only;
    if (selected)
      task->selected = selected->selected;
  }
  return task;
}

progress advance(native_task& task, bool closing, bool& initializing) noexcept {
  if (!task.done.load(std::memory_order_acquire)) {
    if (!task.worker.joinable()) {
      if (closing)
        return {};
      // 同一实例最多启动一个原生创建线程。其他请求可取消，不阻塞宿主。
      if (initializing)
        return {close_blocker::initialization};
#if defined(__cpp_exceptions)
      try {
#endif
        task.worker = std::thread([&task] {
#if defined(__cpp_exceptions)
          try {
#endif
            task.result = task.initialize();
#if defined(__cpp_exceptions)
          } catch (const std::bad_alloc&) {
            task.result = {{}, caors::errc::out_of_memory};
          } catch (...) {
            task.result = {{}, caors::errc::backend_failure};
          }
#endif
          task.done.store(true, std::memory_order_release);
        });
        initializing = true;
#if defined(__cpp_exceptions)
      } catch (...) {
        return {{}, caors::errc::out_of_memory};
      }
#endif
    }
    return {close_blocker::initialization};
  }
  if (task.worker.joinable()) {
    task.worker.join();
    initializing = false;
    // 默认路径的两阶段之间交还宿主。取消已生效时不得再启动逻辑设备创建。
    if (!closing && !task.adapter_only && task.result.stage == request_stage::adapter &&
        task.result.code == caors::errc::success) {
      task.done.store(false, std::memory_order_relaxed);
      return {close_blocker::initialization};
    }
  }
  return closing ? progress{} : task.result;
}

namespace {
struct probe final : execution {
  ~probe() override { retire(); }

  native_task* owner{};
  VkFence fence{};
  VkCommandPool pool{};
  submission_evidence start(native_task& task) noexcept override {
    owner = &task;
    auto& api = task.functions;
    VkFenceCreateInfo sync{};
    sync.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkCommandPoolCreateInfo desc{};
    desc.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    desc.queueFamilyIndex = task.selected->family;
    if (api.vkCreateFence(task.device, &sync, nullptr, &fence) != VK_SUCCESS ||
        api.vkCreateCommandPool(task.device, &desc, nullptr, &pool) != VK_SUCCESS)
      return submission_evidence::rejected_consumed;
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = pool;
    allocate.commandBufferCount = 1;
    VkCommandBuffer commands{};
    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (api.vkAllocateCommandBuffers(task.device, &allocate, &commands) != VK_SUCCESS ||
        api.vkBeginCommandBuffer(commands, &begin) != VK_SUCCESS ||
        api.vkEndCommandBuffer(commands) != VK_SUCCESS)
      return submission_evidence::rejected_consumed;
    VkSubmitInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    info.commandBufferCount = 1;
    info.pCommandBuffers = &commands;
    const auto result = api.vkQueueSubmit(task.queue, 1, &info, fence);
    if (result == VK_ERROR_DEVICE_LOST)
      return submission_evidence::device_lost;
    if (result == VK_SUCCESS)
      return submission_evidence::accepted;
    return submission_evidence::indeterminate;
  }
  evidence inspect() noexcept override {
    // 仅该次 fence 等待覆盖的使用在丢失时可解除。提交返回丢失本身没有此保证。
    auto result = owner->functions.vkWaitForFences(owner->device, 1, &fence, VK_TRUE, 0);
    if (result == VK_ERROR_DEVICE_LOST)
      return {caors::errc::backend_failure, true, true};
    if (result == VK_TIMEOUT)
      return {};
    if (result == VK_SUCCESS)
      return {caors::errc::success, true};
    return {caors::errc::backend_failure, false};
  }
  void retire() noexcept override {
    if (pool)
      owner->functions.vkDestroyCommandPool(owner->device, std::exchange(pool, VkCommandPool{}),
                                            nullptr);
    if (fence)
      owner->functions.vkDestroyFence(owner->device, std::exchange(fence, VkFence{}), nullptr);
  }
};
}
batch make_probe() noexcept { return std::unique_ptr<execution>(new (std::nothrow) probe); }

void dispose(native_task* task) noexcept { delete task; }
} // namespace detail
} // namespace granit::gpu
