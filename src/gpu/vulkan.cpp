// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "recording.h"
#include <granit/gpu/backend.h>

#include <caors/platform/config.h>

static_assert(caors::config::has_background_threads && caors::config::has_dynamic_libraries,
              "Vulkan 初始化和呈现清理需要后台线程，Volk 需要动态加载");

#if CAORS_PLATFORM_WINDOWS
#define VK_USE_PLATFORM_WIN32_KHR
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif CAORS_PLATFORM_LINUX
#define VK_USE_PLATFORM_WAYLAND_KHR
#if __has_include(<xcb/xcb.h>)
#define VK_USE_PLATFORM_XCB_KHR
#endif
#endif
#define VOLK_NAMESPACE
#define VOLK_IMPLEMENTATION
#include <algorithm>
#include <spirv_reflect.h>
#include <string>
#include <volk.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

static_assert(VK_HEADER_VERSION == 350 && VOLK_HEADER_VERSION == VK_HEADER_VERSION);

namespace granit::gpu {
backend compiled_backend() noexcept { return backend::vulkan; }

namespace detail {
unsigned supported_sources() noexcept {
  unsigned mask{};
#ifdef VK_USE_PLATFORM_WIN32_KHR
  mask |= bit(surface_kind::win32);
#endif
#ifdef VK_USE_PLATFORM_XCB_KHR
  mask |= bit(surface_kind::xcb);
#endif
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
  mask |= bit(surface_kind::wayland);
#endif
  return mask;
}
caors::errc bind_target(surface_target& t, std::string_view) noexcept {
  if (!t.host || (t.kind == surface_kind::xcb ? !t.id : !t.window))
    return caors::errc::invalid_argument;
#ifdef VK_USE_PLATFORM_WIN32_KHR
  DWORD owner{};
  auto hwnd = static_cast<HWND>(t.window);
  if (!GetWindowThreadProcessId(hwnd, &owner) || owner != GetCurrentProcessId() ||
      reinterpret_cast<void*>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE)) != t.host)
    return caors::errc::invalid_argument;
#endif
  return caors::errc::success;
}
void unbind_target(surface_target&) noexcept {}
namespace {
struct selection {
  VkInstance instance{};
  VolkInstanceTable functions{};
  VkPhysicalDevice physical{};
  std::uint32_t family{};
  device_limits limits{};
  std::uint64_t atom{};
  bool swapchain{};
  bool khr_surface{}, ext_surface{};
  const char* maintenance{};

  ~selection() {
    if (instance)
      functions.vkDestroyInstance(instance, nullptr);
  }
};

// Volk 载入实例表时还会更新全局 vkGetDeviceProcAddr，必须一起串行化。
std::mutex dispatch_lock;

// 选择阶段只临时建立原生表面。公开身份属于宿主实例，各 Vulkan 选择各有实例表。
struct probe_surface {
  selection& gpu;
  VkSurfaceKHR handle{};
  ~probe_surface() {
    if (handle)
      gpu.functions.vkDestroySurfaceKHR(gpu.instance, handle, nullptr);
  }
  template <class F, class Info> bool create(F fn, const Info& info) noexcept {
    VkSurfaceKHR created{};
    if (!fn || fn(gpu.instance, &info, nullptr, &created) != VK_SUCCESS)
      return false;
    handle = created;
    return true;
  }
  bool open(const surface_target& t) noexcept {
    auto& api = gpu.functions;
    if (!api.vkDestroySurfaceKHR)
      return false;
    switch (t.kind) {
#ifdef VK_USE_PLATFORM_WIN32_KHR
    case surface_kind::win32: {
      auto source = t;
      if (bind_target(source, {}) != caors::errc::success)
        return false;
      VkWin32SurfaceCreateInfoKHR info{};
      info.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
      info.hinstance = static_cast<HINSTANCE>(t.host);
      info.hwnd = static_cast<HWND>(t.window);
      return create(api.vkCreateWin32SurfaceKHR, info);
    }
#endif
#ifdef VK_USE_PLATFORM_XCB_KHR
    case surface_kind::xcb: {
      VkXcbSurfaceCreateInfoKHR info{};
      info.sType = VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR;
      info.connection = static_cast<xcb_connection_t*>(t.host);
      info.window = t.id;
      return create(api.vkCreateXcbSurfaceKHR, info);
    }
#endif
#ifdef VK_USE_PLATFORM_WAYLAND_KHR
    case surface_kind::wayland: {
      VkWaylandSurfaceCreateInfoKHR info{};
      info.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
      info.display = static_cast<wl_display*>(t.host);
      info.surface = static_cast<wl_surface*>(t.window);
      return create(api.vkCreateWaylandSurfaceKHR, info);
    }
#endif
    default:
      return false;
    }
  }
};

bool offers(const std::vector<VkExtensionProperties>& list, const char* name) {
  return std::any_of(list.begin(), list.end(),
                     [&](const auto& ext) { return std::strcmp(ext.extensionName, name) == 0; });
}
bool can_swap(selection& gpu) {
  gpu.maintenance = nullptr;
  auto enumerate = gpu.functions.vkEnumerateDeviceExtensionProperties;
  std::uint32_t n{};
  if (enumerate(gpu.physical, nullptr, &n, nullptr) != VK_SUCCESS || !n)
    return false;
  std::vector<VkExtensionProperties> extensions(n);
  if (enumerate(gpu.physical, nullptr, &n, extensions.data()) != VK_SUCCESS)
    return false;
  if (gpu.khr_surface && offers(extensions, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME))
    gpu.maintenance = VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
  else if (gpu.ext_surface && offers(extensions, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME))
    gpu.maintenance = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
  return offers(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME);
}

caors::result<surface_caps> probe(selection& gpu, const surface_target& t,
                                  probe_surface* keep = nullptr,
                                  VkSurfaceCapabilitiesKHR* result = nullptr) {
  auto unsupported = caors::unexpected{caors::error{caors::errc::unsupported}};
  if (!gpu.swapchain)
    return unsupported;
  probe_surface temporary{gpu};
  auto& surface = keep ? *keep : temporary;
  if (!surface.open(t))
    return unsupported;
  auto& api = gpu.functions;
  VkBool32 supported{};
  VkSurfaceCapabilitiesKHR caps{};
  if (api.vkGetPhysicalDeviceSurfaceSupportKHR(gpu.physical, gpu.family, surface.handle,
                                               &supported) != VK_SUCCESS ||
      !supported ||
      api.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu.physical, surface.handle, &caps) !=
          VK_SUCCESS ||
      !(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
    return unsupported;
  if (result)
    *result = caps;
  auto list = [&]<class T>(auto query, std::vector<T>& values) {
    std::uint32_t count{};
    if (query(gpu.physical, surface.handle, &count, nullptr) != VK_SUCCESS || !count)
      return false;
    values.resize(count);
    if (query(gpu.physical, surface.handle, &count, values.data()) != VK_SUCCESS)
      return false;
    values.resize(count);
    return true;
  };
  std::vector<VkSurfaceFormatKHR> formats;
  std::vector<VkPresentModeKHR> modes;
  if (!list(api.vkGetPhysicalDeviceSurfaceFormatsKHR, formats) ||
      !list(api.vkGetPhysicalDeviceSurfacePresentModesKHR, modes))
    return unsupported;
  bool rgba = false, bgra = false;
  for (auto format : formats) {
    if (format.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
      continue;
    rgba |= format.format == VK_FORMAT_R8G8B8A8_UNORM;
    bgra |= format.format == VK_FORMAT_B8G8R8A8_UNORM;
  }
  if (!rgba && !bgra)
    return unsupported;
  auto has = [&](auto mode) { return std::find(modes.begin(), modes.end(), mode) != modes.end(); };
  return caps_builder::make(rgba, bgra, has(VK_PRESENT_MODE_MAILBOX_KHR),
                            has(VK_PRESENT_MODE_IMMEDIATE_KHR));
}
bool matches(selection& gpu, presentation requested) {
  for (const auto& t : requested.targets)
    if (probe(gpu, t).failed())
      return false;
  return true;
}

progress choose(selection& out, device_desc desc, presentation requested) {
  static const auto initialized = volkInitialize();
  if (initialized != VK_SUCCESS || volkGetInstanceVersion() < VK_API_VERSION_1_3)
    return {{}, caors::errc::unsupported, request_stage::instance};
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.apiVersion = VK_API_VERSION_1_3;
  VkInstanceCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  info.pApplicationInfo = &app;
  const char* extensions[7]{};
  if (requested.kinds) {
    extensions[info.enabledExtensionCount++] = VK_KHR_SURFACE_EXTENSION_NAME;
    if (requested.kinds & bit(surface_kind::win32))
      extensions[info.enabledExtensionCount++] = "VK_KHR_win32_surface";
    if (requested.kinds & bit(surface_kind::xcb))
      extensions[info.enabledExtensionCount++] = "VK_KHR_xcb_surface";
    if (requested.kinds & bit(surface_kind::wayland))
      extensions[info.enabledExtensionCount++] = "VK_KHR_wayland_surface";
    std::uint32_t n{};
    if (vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr) == VK_SUCCESS && n) {
      std::vector<VkExtensionProperties> list(n);
      if (vkEnumerateInstanceExtensionProperties(nullptr, &n, list.data()) == VK_SUCCESS &&
          offers(list, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
        extensions[info.enabledExtensionCount++] = VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
        out.khr_surface = offers(list, VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
        out.ext_surface = offers(list, VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
        if (out.khr_surface)
          extensions[info.enabledExtensionCount++] = VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME;
        if (out.ext_surface)
          extensions[info.enabledExtensionCount++] = VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME;
      }
    }
    info.ppEnabledExtensionNames = extensions;
  }
  VkInstance instance{};
  auto created = vkCreateInstance(&info, nullptr, &instance);
  if (created == VK_ERROR_EXTENSION_NOT_PRESENT && requested.kinds) {
    if (!requested.targets.empty())
      return {{}, caors::errc::unsupported, request_stage::instance};
    // 声明可选来源的宿主仍可请求纯离屏设备。
    requested.kinds = 0;
    info.enabledExtensionCount = 0;
    info.ppEnabledExtensionNames = nullptr;
    created = vkCreateInstance(&info, nullptr, &instance);
  }
  if (created != VK_SUCCESS)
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
      out.swapchain = requested.kinds && can_swap(out);
      if (!matches(out, requested))
        continue;
      out.atom = std::max<std::uint64_t>(4, base.limits.nonCoherentAtomSize);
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
  presentation requested{};
  std::shared_ptr<selection> selected;
  VkDevice device{};
  VkQueue queue{};
  bool rendering{};
  bool maintenance{}, khr_release{}, waiting_queue{};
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
      return choose(*selected, desc, requested);
    }
    auto& gpu = *selected;
    if (gpu.limits.max_buffer_size < desc.required_limits.max_buffer_size)
      return {{}, caors::errc::unsupported, request_stage::device, gpu.limits};
    if (!matches(gpu, requested))
      return {{}, caors::errc::unsupported, request_stage::device};
    constexpr float priority = 1.0f;
    VkDeviceQueueCreateInfo family{};
    family.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    family.queueFamilyIndex = gpu.family;
    family.queueCount = 1;
    family.pQueuePriorities = &priority;
    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    VkPhysicalDeviceDynamicRenderingFeatures dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    VkPhysicalDeviceFeatures2 features{};
    features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    VkPhysicalDeviceSwapchainMaintenance1FeaturesKHR extra{};
    extra.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_KHR;
    if (gpu.swapchain && gpu.maintenance)
      dynamic.pNext = &extra;
    features.pNext = &dynamic;
    gpu.functions.vkGetPhysicalDeviceFeatures2(gpu.physical, &features);
    rendering = dynamic.dynamicRendering != 0;
    info.pNext = &dynamic;
    const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, gpu.maintenance};
    maintenance = extra.swapchainMaintenance1 != 0;
    if (!maintenance)
      dynamic.pNext = nullptr;
    else
      khr_release =
          std::strcmp(gpu.maintenance, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME) == 0;
    if (gpu.swapchain) {
      info.enabledExtensionCount = maintenance ? 2 : 1;
      info.ppEnabledExtensionNames = extensions;
    }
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

bool presentation_busy(native_task& task) noexcept { return task.waiting_queue; }
namespace {
VkFormat color_format(texture_format format) noexcept {
  return format == texture_format::bgra8_unorm ? VK_FORMAT_B8G8R8A8_UNORM
                                               : VK_FORMAT_R8G8B8A8_UNORM;
}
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
  std::vector<slot> images;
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
  caors::errc open(const surface_target& t) {
    using caors::errc;
    VkSurfaceCapabilitiesKHR limits{};
    auto caps = probe(*task.selected, t, &surface, &limits);
    if (!caps.ok() || !supports(caps.value(), actual))
      return errc::unsupported;
    auto& pixels = actual.pixels;
    if (!pixels.width || !pixels.height)
      return errc::success;
    if (limits.currentExtent.width != UINT32_MAX) {
      pixels = {limits.currentExtent.width, limits.currentExtent.height};
    } else {
      pixels.width =
          std::clamp(pixels.width, limits.minImageExtent.width, limits.maxImageExtent.width);
      pixels.height =
          std::clamp(pixels.height, limits.minImageExtent.height, limits.maxImageExtent.height);
    }
    if (!pixels.width || !pixels.height)
      return errc::success;
    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = surface.handle;
    info.minImageCount = limits.minImageCount;
    if (!limits.maxImageCount || limits.maxImageCount > info.minImageCount)
      ++info.minImageCount;
    info.imageFormat = color_format(actual.color.format);
    info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    info.imageExtent = {pixels.width, pixels.height};
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = limits.currentTransform;
    info.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
        limits.supportedCompositeAlpha & (0u - limits.supportedCompositeAlpha));
    info.presentMode = actual.mode == present_mode::mailbox     ? VK_PRESENT_MODE_MAILBOX_KHR
                       : actual.mode == present_mode::immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR
                                                                : VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;
    VkSwapchainKHR created{};
    auto status = task.functions.vkCreateSwapchainKHR(task.device, &info, nullptr, &created);
    if (status == VK_SUCCESS) {
      handle = created;
      auto& api = task.functions;
      std::uint32_t count{};
      if (api.vkGetSwapchainImagesKHR(task.device, handle, &count, nullptr) != VK_SUCCESS || !count)
        return errc::backend_failure;
      std::vector<VkImage> native(count);
      if (api.vkGetSwapchainImagesKHR(task.device, handle, &count, native.data()) != VK_SUCCESS)
        return errc::backend_failure;
      images.resize(count);
      VkFenceCreateInfo fence{};
      fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      VkSemaphoreCreateInfo sem{};
      sem.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      VkFence acquired{};
      if (api.vkCreateFence(task.device, &fence, nullptr, &acquired) != VK_SUCCESS)
        return errc::backend_failure;
      available = acquired;
      for (std::uint32_t i = 0; i < count; ++i) {
        images[i].image = native[i];
        VkSemaphore signal{};
        if (api.vkCreateSemaphore(task.device, &sem, nullptr, &signal) != VK_SUCCESS)
          return errc::backend_failure;
        images[i].rendered = signal;
        if (task.maintenance) {
          VkFence proof{};
          if (api.vkCreateFence(task.device, &fence, nullptr, &proof) != VK_SUCCESS)
            return errc::backend_failure;
          images[i].presented = proof;
        }
      }
      return errc::success;
    }
    lost = status == VK_ERROR_DEVICE_LOST;
    if (status == VK_ERROR_OUT_OF_HOST_MEMORY || status == VK_ERROR_OUT_OF_DEVICE_MEMORY)
      return errc::out_of_memory;
    return errc::backend_failure;
  }
};
}
native_chain* configure_target(native_task& task, const surface_target& t,
                               swapchain_desc desc) noexcept {
  auto* out = new (std::nothrow) window_chain(task);
  if (!out)
    return nullptr;
  out->actual = desc;
  // Win32 驱动可能向窗口线程发送消息，宿主必须能继续泵送事件。
#if defined(__cpp_exceptions)
  try {
#endif
    out->worker = std::thread([out, t] {
#if defined(__cpp_exceptions)
      try {
#endif
        out->code = out->open(t);
#if defined(__cpp_exceptions)
      } catch (...) {
        out->code = caors::errc::out_of_memory;
      }
#endif
      out->done.store(true, std::memory_order_release);
    });
#if defined(__cpp_exceptions)
  } catch (...) {
    delete out;
    return nullptr;
  }
#endif
  return out;
}

caors::result<surface_caps> inspect_target(native_task& task, const surface_target& t) noexcept {
#if defined(__cpp_exceptions)
  try {
#endif
    return probe(*task.selected, t);
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
#endif
}
native_task* prepare(device_desc desc, bool adapter_only, native_task* selected,
                     presentation requested) noexcept {
  auto* task = new (std::nothrow) native_task{};
  if (task) {
    task->desc = desc;
    task->requested = requested;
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
struct command_execution final : recorded_work {
  ~command_execution() override { retire(); }

  native_task* owner{};
  VkFence fence{};
  VkDeviceMemory download_memory{};
  VkCommandPool pool{};
  VkCommandBuffer commands{};
  bool stage(command_use&, const std::byte*) noexcept override;
  bool pass(pass_action, const command_use*, std::uint32_t, std::uint32_t,
            std::uint32_t) noexcept override;
  void transfer_barrier() noexcept;
  void render_barrier(bool entering) noexcept;
  VkImage presenting{};
  void encode(const command_use&, std::uint64_t) noexcept override;
  bool finish() noexcept override {
    for (const auto& use : uses) {
      if (!use.target || !use.target->native || use.target->native->direct != map_access::read)
        continue;
      VkMemoryBarrier host{};
      host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      owner->functions.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                            VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0,
                                            nullptr);
      break;
    }
    return owner->functions.vkEndCommandBuffer(commands) == VK_SUCCESS;
  }
  bool begin(native_task& task) noexcept {
    owner = &task;
    rendering = task.rendering;
    VkPhysicalDeviceProperties props{};
    task.selected->functions.vkGetPhysicalDeviceProperties(task.selected->physical, &props);
    std::copy_n(props.limits.maxComputeWorkGroupCount, 3, max_groups);
    auto& api = task.functions;
    VkFenceCreateInfo sync{};
    sync.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkCommandPoolCreateInfo desc{};
    desc.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    desc.queueFamilyIndex = task.selected->family;
    if (api.vkCreateFence(task.device, &sync, nullptr, &fence) != VK_SUCCESS ||
        api.vkCreateCommandPool(task.device, &desc, nullptr, &pool) != VK_SUCCESS)
      return false;
    VkCommandBufferAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocate.commandPool = pool;
    allocate.commandBufferCount = 1;

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (api.vkAllocateCommandBuffers(task.device, &allocate, &commands) != VK_SUCCESS ||
        api.vkBeginCommandBuffer(commands, &begin) != VK_SUCCESS)
      return false;
    return true;
  }
  submission_evidence start(native_task& task) noexcept override {
    if (!owner && (!begin(task) || !finish()))
      return submission_evidence::rejected_consumed;
    auto& api = task.functions;
    VkSubmitInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    info.commandBufferCount = 1;
    info.pCommandBuffers = &commands;
    if (acquired) {
      auto& chain = static_cast<window_chain&>(*acquired->chain);
      info.signalSemaphoreCount = 1;
      info.pSignalSemaphores = &chain.images[chain.index].rendered;
    }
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
    if (result == VK_SUCCESS) {
      if (download_memory) {
        auto& api = owner->functions;
        void* data{};
        auto status = api.vkMapMemory(owner->device, download_memory, 0, VK_WHOLE_SIZE, 0, &data);
        if (status == VK_SUCCESS) {
          VkMappedMemoryRange range{};
          range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
          range.memory = download_memory;
          range.size = VK_WHOLE_SIZE;
          status = api.vkInvalidateMappedMemoryRanges(owner->device, 1, &range);
          if (status == VK_SUCCESS)
            output->copy(data);
          api.vkUnmapMemory(owner->device, download_memory);
        }
        if (status == VK_ERROR_DEVICE_LOST)
          return {caors::errc::backend_failure, true, true};
      }
      return {caors::errc::success, true};
    }
    return {caors::errc::backend_failure, false};
  }
  void retire() noexcept override {
    if (pool)
      owner->functions.vkDestroyCommandPool(owner->device, std::exchange(pool, VkCommandPool{}),
                                            nullptr);
    uses.clear();
    if (fence)
      owner->functions.vkDestroyFence(owner->device, std::exchange(fence, VkFence{}), nullptr);
  }
};
}
batch make_probe() noexcept {
  return std::unique_ptr<execution>(new (std::nothrow) command_execution);
}

namespace {
VkResult allocate_memory(native_task& task, VkMemoryRequirements req, VkDeviceMemory& memory,
                         VkMemoryPropertyFlags required = 0,
                         VkMemoryPropertyFlags preferred = 0) noexcept {
  auto& f = task.functions;
  VkResult result{VK_ERROR_FEATURE_NOT_PRESENT};
  VkPhysicalDeviceMemoryProperties props{};
  task.selected->functions.vkGetPhysicalDeviceMemoryProperties(task.selected->physical, &props);
  VkMemoryAllocateInfo alloc{};
  alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  alloc.allocationSize = req.size;
  for (int pass = preferred ? 0 : 1; pass < 2; ++pass) {
    for (std::uint32_t i = 0; i < props.memoryTypeCount; ++i) {
      if (preferred &&
          ((props.memoryTypes[i].propertyFlags & preferred) == preferred) != (pass == 0))
        continue;
      if ((props.memoryTypes[i].propertyFlags & required) != required ||
          !(req.memoryTypeBits & (1u << i)) ||
          (props.memoryTypes[i].propertyFlags &
           (VK_MEMORY_PROPERTY_PROTECTED_BIT | VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)))
        continue;
      alloc.memoryTypeIndex = i;
      VkDeviceMemory block{};
      result = f.vkAllocateMemory(task.device, &alloc, nullptr, &block);
      if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY)
        continue;
      if (result != VK_SUCCESS)
        return result;
      memory = block;
      return VK_SUCCESS;
    }
  }
  return result;
}

struct image_allocation final : native_resource {
  VkFormat format{};
  bool borrowed{};
  native_task& task;
  VkImage handle{};
  VkDeviceMemory memory{};
  explicit image_allocation(native_task& owner) : task(owner) {}
  ~image_allocation() override {
    auto& f = task.functions;
    if (handle && !borrowed)
      f.vkDestroyImage(task.device, handle, nullptr);
    if (memory)
      f.vkFreeMemory(task.device, memory, nullptr);
  }
  VkResult init(texture_desc d, memory_account& account) noexcept {
    auto& f = task.functions;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    format = color_format(d.format);
    info.format = format;
    info.extent = {d.width, d.height, 1};
    info.mipLevels = d.mip_levels;
    info.arrayLayers = d.layers;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    auto used = [&](texture_usage u) { return (d.usage | u) == d.usage; };
    if (used(texture_usage::render_attachment))
      info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (used(texture_usage::sampled))
      info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (used(texture_usage::copy_src))
      info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (used(texture_usage::copy_dst))
      info.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    auto& gpu = *task.selected;
    VkImageFormatProperties limits{};
    auto result = gpu.functions.vkGetPhysicalDeviceImageFormatProperties(
        gpu.physical, info.format, info.imageType, info.tiling, info.usage, 0, &limits);
    if (result != VK_SUCCESS)
      return result;
    if (d.width > limits.maxExtent.width || d.height > limits.maxExtent.height ||
        d.layers > limits.maxArrayLayers || d.mip_levels > limits.maxMipLevels)
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
    VkImage tmp{};
    result = f.vkCreateImage(task.device, &info, nullptr, &tmp);
    if (result != VK_SUCCESS)
      return result;
    handle = tmp;
    VkMemoryRequirements req{};
    f.vkGetImageMemoryRequirements(task.device, handle, &req);
    auto logical = texture_bytes(d);
    if (!logical || !reserve(account, req.size, logical))
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    result = allocate_memory(task, req, memory);
    if (result != VK_SUCCESS)
      return result;
    return f.vkBindImageMemory(task.device, handle, memory, 0);
  }
};
struct view_allocation final : native_resource {
  native_task& task;
  VkImageView handle{};
  explicit view_allocation(native_task& owner) : task(owner) {}
  ~view_allocation() override {
    if (handle)
      task.functions.vkDestroyImageView(task.device, handle, nullptr);
  }
};
struct allocation final : native_resource {
  native_task& task;
  VkBuffer handle{};
  VkDeviceMemory memory{};
  explicit allocation(native_task& t) : task(t) {}
  caors::errc begin_map(std::byte*& ptr) noexcept override {
    auto& api = task.functions;
    void* data{};
    auto result = api.vkMapMemory(task.device, memory, 0, VK_WHOLE_SIZE, 0, &data);
    if (result == VK_SUCCESS && direct == map_access::read) {
      VkMappedMemoryRange range{};
      range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
      range.memory = memory;
      range.size = VK_WHOLE_SIZE;
      result = api.vkInvalidateMappedMemoryRanges(task.device, 1, &range);
      if (result != VK_SUCCESS)
        api.vkUnmapMemory(task.device, memory);
    }
    if (result != VK_SUCCESS) {
      lost = result == VK_ERROR_DEVICE_LOST;
      return caors::errc::backend_failure;
    }
    ptr = static_cast<std::byte*>(data);
    return caors::errc::success;
  }
  caors::errc end_map(bool flush) noexcept override {
    VkResult result = VK_SUCCESS;
    if (flush) {
      VkMappedMemoryRange range{};
      range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
      range.memory = memory;
      range.size = VK_WHOLE_SIZE;
      result = task.functions.vkFlushMappedMemoryRanges(task.device, 1, &range);
    }
    task.functions.vkUnmapMemory(task.device, memory);
    lost = result == VK_ERROR_DEVICE_LOST;
    return result == VK_SUCCESS ? caors::errc::success : caors::errc::backend_failure;
  }
  ~allocation() override {
    auto& f = task.functions;
    if (handle)
      f.vkDestroyBuffer(task.device, handle, nullptr);
    if (memory)
      f.vkFreeMemory(task.device, memory, nullptr);
  }
  VkResult init(buffer_desc desc, memory_account& account, VkMemoryPropertyFlags required = 0,
                bool page = false) noexcept {
    auto& f = task.functions;
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = desc.size;
    if ((desc.usage | buffer_usage::copy_src) == desc.usage)
      info.usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if ((desc.usage | buffer_usage::copy_dst) == desc.usage)
      info.usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if ((desc.usage | buffer_usage::uniform) == desc.usage)
      info.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if ((desc.usage | buffer_usage::storage) == desc.usage)
      info.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    VkBuffer tmp{};
    auto result = f.vkCreateBuffer(task.device, &info, nullptr, &tmp);
    if (result != VK_SUCCESS)
      return result;
    handle = tmp;
    VkMemoryRequirements req{};
    f.vkGetBufferMemoryRequirements(task.device, handle, &req);
    if (!reserve(account, req.size, page ? 0 : desc.size))
      return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    VkMemoryPropertyFlags preferred{};
    if (desc.memory == memory_intent::device)
      preferred = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    else if (desc.memory == memory_intent::upload)
      preferred = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    else if (desc.memory == memory_intent::readback)
      preferred = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    // 只向独占复制用途的缓冲交付映射，避免绑定组持有隐含访问。
    if (!required && desc.memory == memory_intent::upload && desc.usage == buffer_usage::copy_src)
      direct = map_access::write;
    if (!required && desc.memory == memory_intent::readback && desc.usage == buffer_usage::copy_dst)
      direct = map_access::read;
    if (direct != map_access::none) {
      result = allocate_memory(task, req, memory, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, preferred);
      if ((result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_FEATURE_NOT_PRESENT) &&
          !desc.require_mapping) {
        direct = map_access::none;
        result = allocate_memory(task, req, memory, required, preferred);
      }
    } else
      result = allocate_memory(task, req, memory, required, preferred);
    if (result != VK_SUCCESS)
      return result;
    return f.vkBindBufferMemory(task.device, handle, memory, 0);
  }
};
}
namespace {
native_resource* finish(native_resource* out, VkResult result) noexcept {
  if (result == VK_ERROR_FORMAT_NOT_SUPPORTED || result == VK_ERROR_FEATURE_NOT_PRESENT)
    out->code = caors::errc::unsupported;
  else if (result != VK_SUCCESS) {
    out->lost = result == VK_ERROR_DEVICE_LOST;
    out->code = (result == VK_ERROR_OUT_OF_DEVICE_MEMORY || result == VK_ERROR_OUT_OF_HOST_MEMORY)
                    ? caors::errc::out_of_memory
                    : caors::errc::backend_failure;
  }
  return out;
}

}
native_resource* create_buffer(native_task& task, buffer_desc desc,
                               memory_account& account) noexcept {
  auto* out = new (std::nothrow) allocation(task);
  if (!out)
    return nullptr;
  auto result = out->init(desc, account);
  return finish(out, result);
}
native_resource* create_texture(native_task& task, texture_desc d,
                                memory_account& account) noexcept {
  auto* out = new (std::nothrow) image_allocation(task);
  return out ? finish(out, out->init(d, account)) : nullptr;
}
native_resource* create_view(native_task& task, native_resource& image,
                             texture_view_desc d) noexcept {
  auto* out = new (std::nothrow) view_allocation(task);
  if (!out)
    return nullptr;
  VkImageViewCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  info.image = static_cast<image_allocation&>(image).handle;
  info.viewType = d.layer_count == 1 ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
  info.format = static_cast<image_allocation&>(image).format;
  info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, d.base_mip, d.mip_count, d.base_layer,
                           d.layer_count};
  VkImageView tmp{};
  auto result = task.functions.vkCreateImageView(task.device, &info, nullptr, &tmp);
  if (result == VK_SUCCESS)
    out->handle = tmp;
  return finish(out, result);
}

namespace {
// 零超时取得。返回前须观察取得 Fence，才可复用同一图像的呈现等待信号量。
acquire_error window_chain::acquire(resource_record& view) noexcept {
  using caors::errc;
  using enum acquire_issue;
  auto& api = task.functions;
  auto device = task.device;
  if (!held) {
    auto result = api.vkResetFences(device, 1, &available);
    if (result == VK_SUCCESS)
      result = api.vkAcquireNextImageKHR(device, handle, 0, VK_NULL_HANDLE, available, &index);
    if (result == VK_TIMEOUT || result == VK_NOT_READY)
      return {not_ready, errc::pending};
    if (result == VK_ERROR_OUT_OF_DATE_KHR)
      return {outdated, errc::backend_failure};
    if (result == VK_ERROR_SURFACE_LOST_KHR)
      return {surface_lost, errc::backend_failure};
    if (result == VK_ERROR_DEVICE_LOST) {
      lost = true;
      return {device_lost, errc::backend_failure};
    }
    suboptimal = result == VK_SUBOPTIMAL_KHR;
    if (!suboptimal && result != VK_SUCCESS)
      return {failed, errc::backend_failure};
    held = true;
  }
  auto& slot = images[index];
  auto result = api.vkWaitForFences(device, 1, &available, VK_TRUE, 0);
  if (result == VK_SUCCESS && slot.pending) {
    result = api.vkWaitForFences(device, 1, &slot.presented, VK_TRUE, 0);
    if (result == VK_SUCCESS) {
      slot.pending = false;
      result = api.vkResetFences(device, 1, &slot.presented);
    }
  }
  if (result == VK_TIMEOUT)
    return {not_ready, errc::pending};
  if (result == VK_ERROR_DEVICE_LOST) {
    lost = true;
    return {device_lost, errc::backend_failure};
  }
  if (result != VK_SUCCESS)
    return {failed, errc::backend_failure};
  auto* image = new (std::nothrow) image_allocation(task);
  if (!image)
    return {failed, errc::out_of_memory};
  image->handle = slot.image;
  image->borrowed = true;
  image->format = color_format(actual.color.format);
  view.parent->native.reset(image);
  view.native.reset(create_view(task, *image, view.view));
  if (!view.native)
    return {failed, errc::out_of_memory};
  if (view.native->lost) {
    lost = true;
    return {device_lost, errc::backend_failure};
  }
  if (view.native->code != errc::success)
    return {failed, view.native->code};
  return {};
}
present_receipt window_chain::present() noexcept {
  using caors::errc;
  using enum present_disposition;
  auto& slot = images[index];
  VkPresentInfoKHR info{};
  info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  info.swapchainCount = 1;
  info.pSwapchains = &handle;
  info.pImageIndices = &index;
  info.waitSemaphoreCount = 1;
  info.pWaitSemaphores = &slot.rendered;
  VkSwapchainPresentFenceInfoKHR proof{};
  if (task.maintenance) {
    proof.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_KHR;
    proof.swapchainCount = 1;
    proof.pFences = &slot.presented;
    info.pNext = &proof;
  }
  auto status = task.functions.vkQueuePresentKHR(task.queue, &info);
  if (status == VK_ERROR_OUT_OF_DEVICE_MEMORY || status == VK_ERROR_OUT_OF_HOST_MEMORY)
    return {retained, target_state::ready, errc::out_of_memory};
  held = false;
  if (status != VK_SUCCESS && status != VK_SUBOPTIMAL_KHR && status != VK_ERROR_OUT_OF_DATE_KHR &&
      status != VK_ERROR_SURFACE_LOST_KHR) {
    lost = status == VK_ERROR_DEVICE_LOST;
    unknown = !lost;
    return {indeterminate, target_state::failed, errc::backend_failure};
  }
  this->queued = true;
  slot.pending = task.maintenance;
  if (status == VK_ERROR_SURFACE_LOST_KHR)
    return {present_disposition::queued, target_state::lost, errc::backend_failure};
  if (status == VK_ERROR_OUT_OF_DATE_KHR)
    return {present_disposition::queued, target_state::outdated, errc::backend_failure};
  return {present_disposition::queued,
          (suboptimal || status == VK_SUBOPTIMAL_KHR) ? target_state::outdated
                                                      : target_state::ready,
          {}};
}

bool window_chain::retire() noexcept {
  auto& api = task.functions;
  if (unknown) {
    code = caors::errc::backend_failure;
    return false;
  }
  if (held) {
    auto result = api.vkWaitForFences(task.device, 1, &available, VK_TRUE, 0);
    if (result == VK_TIMEOUT)
      return false;
    if (result == VK_SUCCESS && task.maintenance) {
      VkReleaseSwapchainImagesInfoKHR release{};
      release.sType = VK_STRUCTURE_TYPE_RELEASE_SWAPCHAIN_IMAGES_INFO_KHR;
      release.swapchain = handle;
      release.imageIndexCount = 1;
      release.pImageIndices = &index;
      result = task.khr_release ? api.vkReleaseSwapchainImagesKHR(task.device, &release)
                                : api.vkReleaseSwapchainImagesEXT(task.device, &release);
    }
    if (result == VK_ERROR_DEVICE_LOST)
      lost = true;
    else if (result != VK_SUCCESS) {
      code = caors::errc::backend_failure;
      return false;
    }
    held = false;
  }
  if (!queued)
    return true;
  if (task.maintenance) {
    for (auto& entry : images) {
      if (!entry.pending)
        continue;
      auto result = api.vkWaitForFences(task.device, 1, &entry.presented, VK_TRUE, 0);
      if (result == VK_TIMEOUT)
        return false;
      if (result == VK_ERROR_DEVICE_LOST)
        lost = true;
      else if (result != VK_SUCCESS) {
        code = caors::errc::backend_failure;
        return false;
      }
      entry.pending = false;
    }
    return true;
  }
  // ADR-010：仅在旧代退出时占用呈现队列，宿主轮询不等待驱动。
  if (idle.joinable()) {
    if (!finished.load(std::memory_order_acquire))
      return false;
    idle.join();
    task.waiting_queue = false;
    if (idle_result == VK_ERROR_DEVICE_LOST)
      lost = true;
    else if (idle_result != VK_SUCCESS) {
      unknown = true;
      code = caors::errc::backend_failure;
      return false;
    }
    return true;
  }
  if (task.waiting_queue)
    return false;
#if defined(__cpp_exceptions)
  try {
#endif
    idle = std::thread([this] {
      idle_result = task.functions.vkQueueWaitIdle(task.queue);
      finished.store(true, std::memory_order_release);
    });
    task.waiting_queue = true;
#if defined(__cpp_exceptions)
  } catch (...) {
    code = caors::errc::out_of_memory;
  }
#endif
  return false;
}
struct sampler_allocation final : native_resource {
  native_task& task;
  VkSampler handle{};
  explicit sampler_allocation(native_task& owner) : task(owner) {}
  ~sampler_allocation() override {
    if (handle)
      task.functions.vkDestroySampler(task.device, handle, nullptr);
  }
};
}
native_resource* create_sampler(native_task& task, sampler_desc d) noexcept {
  auto* out = new (std::nothrow) sampler_allocation(task);
  if (!out)
    return nullptr;
  VkSamplerCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  constexpr VkSamplerAddressMode addresses[] = {VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                                VK_SAMPLER_ADDRESS_MODE_REPEAT,
                                                VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT};
  info.addressModeU = addresses[static_cast<unsigned>(d.address_u)];
  info.addressModeV = addresses[static_cast<unsigned>(d.address_v)];
  info.addressModeW = addresses[static_cast<unsigned>(d.address_w)];
  constexpr VkCompareOp comparisons[] = {
      VK_COMPARE_OP_NEVER,         VK_COMPARE_OP_NEVER,
      VK_COMPARE_OP_LESS,          VK_COMPARE_OP_EQUAL,
      VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER,
      VK_COMPARE_OP_NOT_EQUAL,     VK_COMPARE_OP_GREATER_OR_EQUAL,
      VK_COMPARE_OP_ALWAYS};
  info.compareEnable = d.compare != compare_mode::disabled;
  info.compareOp = comparisons[static_cast<unsigned>(d.compare)];
  info.minFilter = d.min_filter == filter_mode::linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  info.magFilter = d.mag_filter == filter_mode::linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
  info.mipmapMode = d.mip_filter == filter_mode::linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR
                                                        : VK_SAMPLER_MIPMAP_MODE_NEAREST;
  info.maxLod = VK_LOD_CLAMP_NONE;
  VkSampler tmp{};
  auto result = task.functions.vkCreateSampler(task.device, &info, nullptr, &tmp);
  if (result == VK_SUCCESS)
    out->handle = tmp;
  return finish(out, result);
}

namespace {
struct module_allocation final : native_resource {
  native_task& task;
  VkShaderModule handle{};
  SpvReflectShaderModule reflection{};
  bool reflected{};
  explicit module_allocation(native_task& owner) : task(owner) {}
  ~module_allocation() override {
    if (reflected)
      spvReflectDestroyShaderModule(&reflection);
    if (handle)
      task.functions.vkDestroyShaderModule(task.device, handle, nullptr);
  }
};
}
shader_format shader_target() noexcept { return shader_format::spirv; }
native_resource* create_shader(native_task& task, shader_code code) noexcept {
  auto* out = new (std::nothrow) module_allocation(task);
  if (!out)
    return nullptr;
  VkShaderModuleCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize = static_cast<std::size_t>(code.count()) * sizeof(std::uint32_t);
  info.pCode = static_cast<const std::uint32_t*>(code.data());
  auto reflection = spvReflectCreateShaderModule(info.codeSize, info.pCode, &out->reflection);
  if (reflection != SPV_REFLECT_RESULT_SUCCESS) {
    out->code = reflection == SPV_REFLECT_RESULT_ERROR_ALLOC_FAILED ? caors::errc::out_of_memory
                                                                    : caors::errc::unsupported;
    return out;
  }
  out->reflected = true;
  VkShaderModule module{};
  auto result = task.functions.vkCreateShaderModule(task.device, &info, nullptr, &module);
  if (result == VK_SUCCESS)
    out->handle = module;
  return finish(out, result);
}

binding_limits query_binding_limits(native_task& task) noexcept {
  auto& gpu = *task.selected;
  VkPhysicalDeviceProperties properties{};
  gpu.functions.vkGetPhysicalDeviceProperties(gpu.physical, &properties);
  auto& p = properties.limits;
  binding_limits caps;
  caps.pipeline.graphics = task.rendering;
  std::copy_n(p.maxComputeWorkGroupCount, 3, caps.pipeline.max_workgroups);
  caps.groups = p.maxBoundDescriptorSets;
  caps.alignment[0] = p.minUniformBufferOffsetAlignment;
  caps.alignment[1] = p.minStorageBufferOffsetAlignment;
  caps.range[0] = p.maxUniformBufferRange;
  caps.range[1] = p.maxStorageBufferRange;
  caps.stage = {p.maxPerStageDescriptorUniformBuffers, p.maxPerStageDescriptorStorageBuffers,
                p.maxPerStageDescriptorSampledImages, p.maxPerStageDescriptorSamplers};
  caps.total = {p.maxDescriptorSetUniformBuffers, p.maxDescriptorSetStorageBuffers,
                p.maxDescriptorSetSampledImages, p.maxDescriptorSetSamplers};
  caps.dynamic[0] = p.maxDescriptorSetUniformBuffersDynamic;
  caps.dynamic[1] = p.maxDescriptorSetStorageBuffersDynamic;
  caps.stage_resources = p.maxPerStageResources;
  return caps;
}

namespace {
VkDescriptorType descriptor_type(const binding_layout& field) noexcept {
  switch (field.kind) {
  case binding_kind::uniform_buffer:
    return field.dynamic ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                         : VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  case binding_kind::storage_buffer:
  case binding_kind::read_only_storage:
    return field.dynamic ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
                         : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
  case binding_kind::texture_2d:
    return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  case binding_kind::sampler:
    return VK_DESCRIPTOR_TYPE_SAMPLER;
  }
  return VK_DESCRIPTOR_TYPE_MAX_ENUM;
}

struct binding_allocation final : native_resource {
  native_task& task;
  VkDescriptorSetLayout layout{};
  VkPipelineLayout pipeline{};
  VkDescriptorPool pool{};
  VkDescriptorSet set{};
  explicit binding_allocation(native_task& t) : task(t) {}
  ~binding_allocation() override {
    auto& f = task.functions;
    if (pool)
      f.vkDestroyDescriptorPool(task.device, pool, nullptr);
    if (pipeline)
      f.vkDestroyPipelineLayout(task.device, pipeline, nullptr);
    if (layout)
      f.vkDestroyDescriptorSetLayout(task.device, layout, nullptr);
  }
  VkResult init_layout(const binding_data& data) {
    std::vector<VkDescriptorSetLayoutBinding> fields;
    for (auto& field : data.fields) {
      auto visibility = static_cast<unsigned>(field.visibility);
      VkShaderStageFlags stages{};
      if (visibility & 1u)
        stages |= VK_SHADER_STAGE_VERTEX_BIT;
      if (visibility & 2u)
        stages |= VK_SHADER_STAGE_FRAGMENT_BIT;
      if (visibility & 4u)
        stages |= VK_SHADER_STAGE_COMPUTE_BIT;
      fields.push_back({field.binding, descriptor_type(field), 1, stages, nullptr});
    }
    VkDescriptorSetLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    info.bindingCount = static_cast<std::uint32_t>(fields.size());
    info.pBindings = fields.data();
    VkDescriptorSetLayoutSupport support{};
    support.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT;
    task.functions.vkGetDescriptorSetLayoutSupport(task.device, &info, &support);
    if (!support.supported)
      return VK_ERROR_FEATURE_NOT_PRESENT;
    VkDescriptorSetLayout tmp{};
    auto result = task.functions.vkCreateDescriptorSetLayout(task.device, &info, nullptr, &tmp);
    if (result == VK_SUCCESS)
      layout = tmp;
    return result;
  }
  static VkDescriptorSetLayout get_layout(const retained& obj) {
    return static_cast<binding_allocation&>(*obj->native).layout;
  }
  VkResult init_pipeline(const binding_data& data) {
    std::vector<VkDescriptorSetLayout> groups;
    for (auto& layout_record : data.dependencies)
      groups.push_back(get_layout(layout_record));
    VkPipelineLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount = static_cast<std::uint32_t>(groups.size());
    info.pSetLayouts = groups.data();
    VkPipelineLayout tmp{};
    auto result = task.functions.vkCreatePipelineLayout(task.device, &info, nullptr, &tmp);
    if (result == VK_SUCCESS)
      pipeline = tmp;
    return result;
  }
  VkResult init_group(const resource_record& record) {
    auto& fields = record.parent->bindings->fields;
    auto& data = *record.bindings;
    std::vector<VkDescriptorPoolSize> sizes;
    for (auto& field : fields)
      sizes.push_back({descriptor_type(field), 1});
    VkDescriptorPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    info.maxSets = 1;
    info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    info.pPoolSizes = sizes.data();
    auto& f = task.functions;
    VkDescriptorPool tmp{};
    auto result = f.vkCreateDescriptorPool(task.device, &info, nullptr, &tmp);
    if (result != VK_SUCCESS)
      return result;
    pool = tmp;
    auto source = get_layout(record.parent);
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &source;
    result = f.vkAllocateDescriptorSets(task.device, &allocate, &set);
    if (result != VK_SUCCESS)
      return result;
    std::vector<VkDescriptorBufferInfo> buffer_infos(fields.size());
    std::vector<VkDescriptorImageInfo> images(fields.size());
    std::vector<VkWriteDescriptorSet> writes(fields.size());
    for (std::size_t i = 0; i < fields.size(); ++i) {
      auto& write = writes[i];
      auto& entry = data.entries[i];
      auto& obj = *data.dependencies[i]->native;
      write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      write.dstSet = set;
      write.dstBinding = entry.number;
      write.descriptorCount = 1;
      write.descriptorType = descriptor_type(fields[i]);
      if (fields[i].kind == binding_kind::sampler) {
        images[i].sampler = static_cast<sampler_allocation&>(obj).handle;
        write.pImageInfo = &images[i];
      } else if (fields[i].kind == binding_kind::texture_2d) {
        images[i].imageView = static_cast<view_allocation&>(obj).handle;
        images[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        write.pImageInfo = &images[i];
      } else {
        buffer_infos[i] = {static_cast<allocation&>(obj).handle, entry.offset, entry.size};
        write.pBufferInfo = &buffer_infos[i];
      }
    }
    if (!writes.empty())
      f.vkUpdateDescriptorSets(task.device, static_cast<std::uint32_t>(writes.size()),
                               writes.data(), 0, nullptr);
    return VK_SUCCESS;
  }
};
}
native_resource* create_bindings(native_task& task, const resource_record& record) {
  auto obj = std::make_unique<binding_allocation>(task);
  auto result = record.kind == request_stage::bind_group_layout ? obj->init_layout(*record.bindings)
                : record.kind == request_stage::pipeline_layout
                    ? obj->init_pipeline(*record.bindings)
                    : obj->init_group(record);
  if (result == VK_ERROR_FEATURE_NOT_PRESENT) {
    obj->code = caors::errc::unsupported;
    return obj.release();
  }
  return finish(obj.release(), result);
}

namespace {
struct pipeline_allocation final : native_resource {
  native_task& task;
  VkPipeline handle{};
  explicit pipeline_allocation(native_task& t) : task(t) {}
  ~pipeline_allocation() override {
    if (handle)
      task.functions.vkDestroyPipeline(task.device, handle, nullptr);
  }
};
bool check_binding(const SpvReflectDescriptorBinding& b, const binding_data& layout,
                   shader_stage stage) {
  if (b.count != 1 || b.array.dims_count)
    return false;
  shader_binding req{b.set, b.binding, {}, stage};
  switch (b.descriptor_type) {
  case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
  case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER: {
    bool uniform = b.descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bool readonly = (b.decoration_flags & SPV_REFLECT_DECORATION_NON_WRITABLE) != 0 ||
                    b.resource_type == SPV_REFLECT_RESOURCE_FLAG_SRV;
    req.kind = uniform    ? binding_kind::uniform_buffer
               : readonly ? binding_kind::read_only_storage
                          : binding_kind::storage_buffer;
    if (!uniform && !readonly && stage != shader_stage::compute)
      return false;
    // 存储块的总大小可能为零。只接受能确定静态范围的成员。
    for (unsigned i = 0; i < b.block.member_count; ++i) {
      auto& member = b.block.members[i];
      if (!member.size || !member.type_description ||
          member.type_description->op == SpvOpTypeRuntimeArray)
        return false;
      req.min_size = std::max(req.min_size, std::uint64_t(member.offset) + member.size);
    }
    if (!req.min_size)
      return false;
    break;
  }
  case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
    req.kind = binding_kind::sampler;
    break;
  case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
    if (b.image.dim != SpvDim2D || b.image.arrayed || b.image.ms || b.image.depth)
      return false;
    req.kind = binding_kind::texture_2d;
    break;
  default:
    return false;
  }
  return compatible(layout, req);
}
// 使用除法比较总线程数，避免过大的维度乘积回绕。
constexpr bool fits_workgroup(unsigned x, unsigned y, unsigned z, const std::uint32_t (&limit)[3],
                              std::uint32_t total) {
  return x && y && z && x <= limit[0] && y <= limit[1] && z <= limit[2] && x <= total / y / z;
}
static_assert(fits_workgroup(8, 8, 4, {256, 256, 64}, 256));
static_assert(!fits_workgroup(1, 1, 65, {256, 256, 64}, 256));
static_assert(!fits_workgroup(8, 8, 5, {256, 256, 64}, 256));
static_assert(!fits_workgroup(65536, 65536, 1, {65536, 65536, 1}, 1024));
static_assert(!fits_workgroup(8, 0, 1, {256, 256, 64}, 256));
bool check_entry(const SpvReflectEntryPoint& entry, const binding_data& layout, shader_stage stage,
                 const VkPhysicalDeviceLimits& caps) {
  if (entry.used_push_constant_count)
    return false;
  for (unsigned i = 0; i < entry.descriptor_set_count; ++i) {
    auto& set = entry.descriptor_sets[i];
    for (unsigned j = 0; j < set.binding_count; ++j)
      if (!check_binding(*set.bindings[j], layout, stage))
        return false;
  }
  if (stage == shader_stage::compute) {
    const auto& s = entry.local_size;
    return fits_workgroup(s.x, s.y, s.z, caps.maxComputeWorkGroupSize,
                          caps.maxComputeWorkGroupInvocations);
  }
  // 首批图形管线仅接受内建输入，不接收顶点属性或用户跨阶段变量。
  for (unsigned i = 0; i < entry.input_variable_count; ++i)
    if (!(entry.input_variables[i]->decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN))
      return false;
  if (stage == shader_stage::fragment)
    return entry.output_variable_count == 1 && entry.output_variables[0]->location == 0 &&
           entry.output_variables[0]->format == SPV_REFLECT_FORMAT_R32G32B32A32_SFLOAT;
  for (unsigned i = 0; i < entry.output_variable_count; ++i) {
    auto& v = *entry.output_variables[i];
    if (v.built_in == SpvBuiltInPosition)
      return true;
    for (unsigned j = 0; j < v.member_count; ++j)
      if (v.members[j].built_in == SpvBuiltInPosition)
        return true;
  }
  return false;
}
VkResult graphics(native_task& task, VkFormat format, VkPipelineLayout layout,
                  const VkPipelineShaderStageCreateInfo* stages, VkPipeline& result) {
  VkPipelineVertexInputStateCreateInfo vertex{};
  vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};
  assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{};
  viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewport.viewportCount = viewport.scissorCount = 1;
  VkPipelineRasterizationStateCreateInfo raster{};
  raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.lineWidth = 1;
  raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  VkPipelineMultisampleStateCreateInfo samples{};
  samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState color{};
  color.colorWriteMask = 15;
  VkPipelineColorBlendStateCreateInfo blend{};
  blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  blend.attachmentCount = 1;
  blend.pAttachments = &color;
  VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};
  dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = states;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = 1;
  rendering.pColorAttachmentFormats = &format;
  VkGraphicsPipelineCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  info.pNext = &rendering;
  info.layout = layout;
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vertex;
  info.pInputAssemblyState = &assembly;
  info.pViewportState = &viewport;
  info.pRasterizationState = &raster;
  info.pMultisampleState = &samples;
  info.pColorBlendState = &blend;
  info.pDynamicState = &dynamic;
  return task.functions.vkCreateGraphicsPipelines(task.device, VK_NULL_HANDLE, 1, &info, nullptr,
                                                  &result);
}
}
native_resource* create_pipeline(native_task& task, const resource_record& record,
                                 const resource_params& params) {
  auto out = std::make_unique<pipeline_allocation>(task);
  const auto& deps = record.bindings->dependencies;
  auto layout = static_cast<binding_allocation&>(*deps[0]->native).pipeline;
  bool compute = record.kind == request_stage::compute_pipeline;
  if (!compute && !task.rendering) {
    out->code = caors::errc::unsupported;
    return out.release();
  }
  VkPhysicalDeviceProperties properties{};
  task.selected->functions.vkGetPhysicalDeviceProperties(task.selected->physical, &properties);
  std::string names[] = {std::string(params.entry.name), std::string(params.fragment.name)};
  VkPipelineShaderStageCreateInfo stages[2]{};
  for (unsigned i = 0; i < (compute ? 1u : 2u); ++i) {
    auto& module = static_cast<module_allocation&>(*deps[i + 1]->native);
    auto stage = compute ? shader_stage::compute
                 : i     ? shader_stage::fragment
                         : shader_stage::vertex;
    auto& info = stages[i];
    info.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage = compute ? VK_SHADER_STAGE_COMPUTE_BIT
                 : i     ? VK_SHADER_STAGE_FRAGMENT_BIT
                         : VK_SHADER_STAGE_VERTEX_BIT;
    info.module = module.handle;
    info.pName = names[i].c_str();
    bool found = false;
    for (unsigned j = 0; j < module.reflection.entry_point_count; ++j) {
      auto& entry = module.reflection.entry_points[j];
      if (static_cast<unsigned>(entry.shader_stage) == static_cast<unsigned>(info.stage) &&
          names[i] == entry.name) {
        found = check_entry(entry, *deps[0]->bindings, stage, properties.limits);
        break;
      }
    }
    if (!found) {
      out->code = caors::errc::invalid_argument;
      return out.release();
    }
  }
  VkResult result;
  if (compute) {
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage = stages[0];
    info.layout = layout;
    result = task.functions.vkCreateComputePipelines(task.device, VK_NULL_HANDLE, 1, &info, nullptr,
                                                     &out->handle);
  } else
    result = graphics(task, color_format(params.color), layout, stages, out->handle);
  return finish(out.release(), result);
}

// 无颜色附件用途的纹理不能切换到附件布局。录制顺序独立，统一在操作后恢复。
VkImageLayout resting_layout(const texture_desc& desc) noexcept {
  return (desc.usage | texture_usage::render_attachment) == desc.usage
             ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
             : VK_IMAGE_LAYOUT_GENERAL;
}
bool command_execution::stage(command_use& use, const std::byte* input) noexcept {
  auto& api = owner->functions;
  allocation* buffer{};
  if (input) {
    auto alignment = owner->selected->atom;
    stage_error = memory->upload(
        use.slice, use.size, alignment,
        [&](std::uint64_t capacity, memory_account& account) -> native_resource* {
          auto* page = new (std::nothrow) allocation(*owner);
          if (!page)
            return nullptr;
          auto result = page->init({capacity, buffer_usage::copy_src, memory_intent::upload},
                                   account, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, true);
          return granit::gpu::detail::finish(page, result);
        },
        [&](const upload_slice& slice) {
          buffer = static_cast<allocation*>(slice.page->buffer.get());
          void* dst{};
          if (api.vkMapMemory(owner->device, buffer->memory, 0, VK_WHOLE_SIZE, 0, &dst) !=
              VK_SUCCESS)
            return false;
          use.copy_input(static_cast<std::byte*>(dst) + slice.offset, input);
          // 切片不共享非一致缓存原子，刷新不能触及另一份在途上传。
          VkMappedMemoryRange range{};
          range.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
          range.memory = buffer->memory;
          range.offset = slice.offset;
          range.size = slice.page->dedicated ? VK_WHOLE_SIZE : slice.reserved;
          auto status = api.vkFlushMappedMemoryRanges(owner->device, 1, &range);
          api.vkUnmapMemory(owner->device, buffer->memory);
          return status == VK_SUCCESS;
        },
        1, &rejection);
    if (stage_error != caors::errc::success)
      return false;
  } else {
    buffer = new (std::nothrow) allocation(*owner);
    if (!buffer)
      return false;
    use.staging.reset(buffer);
    auto result = buffer->init({use.size, buffer_usage::copy_dst, memory_intent::readback},
                               memory->readback, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    if (result != VK_SUCCESS) {
      stage_error = granit::gpu::detail::finish(buffer, result)->code;
      return false;
    }
    download_memory = buffer->memory;
  }
  if (use.kind == access_kind::read_texture || use.kind == access_kind::upload_texture) {
    auto& target = *use.target;
    auto& native = input ? target.native : target.parent->native;
    auto mip = input ? use.region.mip : target.view.base_mip;
    auto layer = input ? use.region.layer : target.view.base_layer;
    auto resting = resting_layout(target.image);
    VkImageMemoryBarrier image{};
    image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    image.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    image.dstAccessMask = input ? VK_ACCESS_TRANSFER_WRITE_BIT : VK_ACCESS_TRANSFER_READ_BIT;
    image.oldLayout = input && use.complete ? VK_IMAGE_LAYOUT_UNDEFINED : resting;
    image.newLayout =
        input ? VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image.image = static_cast<image_allocation&>(*native).handle;
    image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, layer, 1};
    api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &image);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1};
    if (input) {
      region.bufferOffset = use.slice->offset;
      region.bufferRowLength = static_cast<std::uint32_t>(use.pitch / 4);
      region.imageOffset = {static_cast<std::int32_t>(use.region.x),
                            static_cast<std::int32_t>(use.region.y), 0};
      region.imageExtent = {use.region.width, use.region.height, 1};
      api.vkCmdCopyBufferToImage(commands, buffer->handle, image.image, image.newLayout, 1,
                                 &region);
    } else {
      region.bufferRowLength = static_cast<std::uint32_t>(output->pitch / 4);
      region.imageExtent = {output->data.width, output->data.height, 1};
      api.vkCmdCopyImageToBuffer(commands, image.image, image.newLayout, buffer->handle, 1,
                                 &region);
    }
    image.oldLayout = image.newLayout;
    image.newLayout = resting;
    image.srcAccessMask = image.dstAccessMask;
    image.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1,
                             &image);
    return true;
  } else {
    transfer_barrier();
    auto handle = static_cast<allocation&>(*use.target->native).handle;
    VkBufferCopy region{input ? use.slice->offset : use.offset, input ? use.offset : 0, use.size};
    api.vkCmdCopyBuffer(commands, input ? buffer->handle : handle, input ? handle : buffer->handle,
                        1, &region);
  }
  if (!input) {
    VkMemoryBarrier host{};
    host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 1, &host, 0, nullptr, 0, nullptr);
  }
  return true;
}
void command_execution::render_barrier(bool entering) noexcept {
  if (!render_inputs)
    return;
  auto& api = owner->functions;
  constexpr VkPipelineStageFlags shaders =
      VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  if (entering) {
    VkMemoryBarrier memory{};
    memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    memory.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    memory.dstAccessMask = VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
    api.vkCmdPipelineBarrier(commands,
                             VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             shaders, 0, 1, &memory, 0, nullptr, 0, nullptr);
  }
  // 在动态渲染外完成采样转换，结束后恢复队列约定的颜色附件布局。
  for (auto& resource : render_inputs->bindings->dependencies) {
    if (resource->kind != request_stage::texture_view)
      continue;
    auto& view = resource->view;
    VkImageMemoryBarrier image{};
    image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    image.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    image.oldLayout = resting_layout(resource->image);
    image.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    image.image = static_cast<image_allocation&>(*resource->parent->native).handle;
    image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, view.base_mip, 1, view.base_layer, 1};
    VkPipelineStageFlags src = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, dst = shaders;
    if (!entering) {
      std::swap(image.oldLayout, image.newLayout);
      std::swap(src, dst);
      image.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
      image.dstAccessMask =
          VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
    }
    api.vkCmdPipelineBarrier(commands, src, dst, 0, 0, nullptr, 0, nullptr, 1, &image);
  }
}
bool command_execution::pass(pass_action action, const command_use* use, std::uint32_t x,
                             std::uint32_t y, std::uint32_t z) noexcept {
  auto& api = owner->functions;
  if (action == pass_action::end) {
    if (active == pass_kind::render) {
      api.vkCmdEndRendering(commands);
      if (presenting) {
        VkImageMemoryBarrier transition{};
        transition.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        transition.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        transition.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        transition.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        transition.srcQueueFamilyIndex = transition.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        transition.image = std::exchange(presenting, VkImage{});
        transition.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1,
                                 &transition);
      }
      render_barrier(false);
    }
    return true;
  }
  if (action == pass_action::compute)
    return true;
  if (action == pass_action::draw || action == pass_action::dispatch) {
    auto pipeline = static_cast<pipeline_allocation&>(*use->target->native).handle;
    if (action == pass_action::draw) {
      api.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      if (render_inputs) {
        auto& layout = *use->target->bindings->dependencies.front();
        auto handle = static_cast<binding_allocation&>(*layout.native).pipeline;
        auto set = static_cast<binding_allocation&>(*render_inputs->native).set;
        api.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, handle, 0, 1, &set,
                                    0, nullptr);
      }
      api.vkCmdDraw(commands, x, 1, 0, 0);
    } else {
      VkMemoryBarrier barrier{};
      barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
      barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
      api.vkCmdPipelineBarrier(
          commands,
          VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
              VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
      auto& layout = *use->target->bindings->dependencies.front();
      auto handle = static_cast<binding_allocation&>(*layout.native).pipeline;
      api.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
      if (use->source) {
        auto set = static_cast<binding_allocation&>(*use->source->native).set;
        api.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, handle, 0, 1, &set, 0,
                                    nullptr);
      }
      api.vkCmdDispatch(commands, x, y, z);
    }
    return true;
  }
  render_barrier(true);
  auto& target = *use->target;
  auto& view = target.view;
  bool load = action == pass_action::load;
  VkImageMemoryBarrier image{};
  image.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  image.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  image.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  image.oldLayout = load ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
  image.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  image.srcQueueFamilyIndex = image.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  image.image = static_cast<image_allocation&>(*target.parent->native).handle;
  if (target.chain)
    presenting = image.image;
  image.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, view.base_mip, 1, view.base_layer, 1};
  api.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr,
                           1, &image);
  VkRenderingAttachmentInfo color{};
  color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
  color.imageView = static_cast<view_allocation&>(*target.native).handle;
  color.imageLayout = image.newLayout;
  color.loadOp = load ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
  color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  VkRenderingInfo info{};
  info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
  auto& extent = info.renderArea.extent;
  extent = {std::max(1u, target.image.width >> view.base_mip),
            std::max(1u, target.image.height >> view.base_mip)};
  info.layerCount = info.colorAttachmentCount = 1;
  info.pColorAttachments = &color;
  api.vkCmdBeginRendering(commands, &info);
  // 与 WebGPU 一致，裁剪空间的正 Y 指向图像上方。
  VkViewport viewport{0,
                      static_cast<float>(extent.height),
                      static_cast<float>(extent.width),
                      -static_cast<float>(extent.height),
                      0,
                      1};
  api.vkCmdSetViewport(commands, 0, 1, &viewport);
  api.vkCmdSetScissor(commands, 0, 1, &info.renderArea);
  return true;
}
void command_execution::transfer_barrier() noexcept {
  auto& api = owner->functions;
  // 同步整个缓冲区，覆盖此前的传输和计算读写。
  VkMemoryBarrier barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  api.vkCmdPipelineBarrier(commands,
                           VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                               VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}
void command_execution::encode(const command_use& use, std::uint64_t start) noexcept {
  auto& api = owner->functions;
  transfer_barrier();
  auto handle = [](const retained& r) { return static_cast<allocation&>(*r->native).handle; };
  if (use.source) {
    VkBufferCopy region{start, use.offset, use.size};
    api.vkCmdCopyBuffer(commands, handle(use.source), handle(use.target), 1, &region);
  } else
    api.vkCmdFillBuffer(commands, handle(use.target), use.offset, use.size, 0);
}
std::unique_ptr<recorded_work> begin_commands(native_task& task) noexcept {
  std::unique_ptr<command_execution> work(new (std::nothrow) command_execution);
  if (!work || !work->begin(task))
    return {};
  return work;
}
void dispose(native_task* task) noexcept { delete task; }
} // namespace detail
} // namespace granit::gpu
