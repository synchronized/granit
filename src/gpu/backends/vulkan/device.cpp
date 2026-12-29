// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 仅这个翻译单元提供 Volk 实现，其他文件只使用声明和分派表。
#define VOLK_IMPLEMENTATION
#include "surface.h"
#include <caors/containers/vector.h>

namespace granit::gpu {
backend compiled_backend() noexcept { return backend::vulkan; }
} // namespace granit::gpu

namespace granit::gpu::detail {

namespace {
// Volk 载入实例表时还会更新全局 vkGetDeviceProcAddr，必须一起串行化。
std::mutex dispatch_lock;
bool offers(const caors::vector<VkExtensionProperties>& list, const char* name) {
  return std::any_of(list.begin(), list.end(),
                     [&](const auto& ext) { return std::strcmp(ext.extensionName, name) == 0; });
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
  const char* extensions[8]{};
  caors::vector<VkExtensionProperties> list;
  std::uint32_t n{};
  if (vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr) == VK_SUCCESS && n) {
    list.resize(n);
    if (vkEnumerateInstanceExtensionProperties(nullptr, &n, list.data()) != VK_SUCCESS)
      list.clear();
  }
  if (requested.kinds) {
    extensions[info.enabledExtensionCount++] = VK_KHR_SURFACE_EXTENSION_NAME;
    if (requested.kinds & bit(surface_kind::win32))
      extensions[info.enabledExtensionCount++] = "VK_KHR_win32_surface";
    if (requested.kinds & bit(surface_kind::xcb))
      extensions[info.enabledExtensionCount++] = "VK_KHR_xcb_surface";
    if (requested.kinds & bit(surface_kind::wayland))
      extensions[info.enabledExtensionCount++] = "VK_KHR_wayland_surface";
    if (offers(list, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
      extensions[info.enabledExtensionCount++] = VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
      out.khr_surface = offers(list, VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
      out.ext_surface = offers(list, VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
      if (out.khr_surface)
        extensions[info.enabledExtensionCount++] = VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME;
      if (out.ext_surface)
        extensions[info.enabledExtensionCount++] = VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME;
    }
  }
  bool debug = GRANIT_ENABLE_GPU_DEBUG_LABELS && offers(list, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  if (debug)
    extensions[info.enabledExtensionCount++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
  info.ppEnabledExtensionNames = extensions;
  VkInstance instance{};
  auto created = vkCreateInstance(&info, nullptr, &instance);
  if (created == VK_ERROR_EXTENSION_NOT_PRESENT && debug) {
    debug = false;
    --info.enabledExtensionCount;
    created = vkCreateInstance(&info, nullptr, &instance);
  }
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
  if (!debug) {
    api.vkCmdInsertDebugUtilsLabelEXT = nullptr;
    api.vkCmdBeginDebugUtilsLabelEXT = nullptr;
    api.vkCmdEndDebugUtilsLabelEXT = nullptr;
    api.vkSetDebugUtilsObjectNameEXT = nullptr;
  }
  out.instance = instance;
  std::uint32_t count{};
  if (api.vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS)
    return {{}, caors::errc::backend_failure};
  if (!count)
    return {{}, caors::errc::unsupported};
  caors::vector<VkPhysicalDevice> hardware(count);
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
    caors::vector<VkQueueFamilyProperties> families(count);
    api.vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
    constexpr VkQueueFlags required = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    for (std::uint32_t i = 0; i < count; ++i) {
      if (!families[i].queueCount || (families[i].queueFlags & required) != required)
        continue;
      const device_limits available{size.maxBufferSize, base.limits.maxImageDimension2D,
                                    base.limits.maxImageArrayLayers};
      out.family = i;
      out.timestamp_bits = families[i].timestampValidBits;
      out.timestamp_period = props.properties.limits.timestampPeriod;
      out.physical = physical;
      out.swapchain = requested.kinds && out.can_swap();
      if (!matches(out, requested))
        continue;
      // 只报告同一台满足队列和呈现要求的设备，不能拼接不同设备的上限。
      if (!meets_limits(available, desc.required_limits)) {
        if (available.max_buffer_size > best.max_buffer_size)
          best = available;
        continue;
      }
      out.atom = std::max<std::uint64_t>(4, base.limits.nonCoherentAtomSize);
      out.limits = available;
      return {{}, {}, request_stage::adapter, out.limits};
    }
  }
  return {{}, caors::errc::unsupported, request_stage::adapter, best};
}
} // namespace

bool selection::can_swap() {
  maintenance = nullptr;
  auto enumerate = functions.vkEnumerateDeviceExtensionProperties;
  std::uint32_t n{};
  if (enumerate(physical, nullptr, &n, nullptr) != VK_SUCCESS || !n)
    return false;
  caors::vector<VkExtensionProperties> extensions(n);
  if (enumerate(physical, nullptr, &n, extensions.data()) != VK_SUCCESS)
    return false;
  extensions.resize(n);
  if (!offers(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME))
    return false;
  if (khr_surface && offers(extensions, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME))
    maintenance = VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
  else if (ext_surface && offers(extensions, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME))
    maintenance = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
  return true;
}

VkResult native_task::create_device(VkDevice& created) {
  auto& gpu = *selected;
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
  // 原始 Slang 实例索引会读取 BaseInstance，即使绘制的首实例固定为零。
  VkPhysicalDeviceShaderDrawParametersFeatures draw{};
  draw.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES;
  draw.pNext = &dynamic;
  features.pNext = &draw;
  gpu.functions.vkGetPhysicalDeviceFeatures2(gpu.physical, &features);
  VkPhysicalDeviceFeatures enabled{};
  enabled.depthBiasClamp = features.features.depthBiasClamp;
  depth_bias_clamp = enabled.depthBiasClamp != 0;
  enabled.textureCompressionBC = features.features.textureCompressionBC;
  enabled.textureCompressionETC2 = features.features.textureCompressionETC2;
  enabled.textureCompressionASTC_LDR = features.features.textureCompressionASTC_LDR;
  bc = enabled.textureCompressionBC != 0;
  etc2 = enabled.textureCompressionETC2 != 0;
  astc = enabled.textureCompressionASTC_LDR != 0;
  info.pEnabledFeatures = &enabled;
  rendering = dynamic.dynamicRendering != 0;
  draw_parameters = draw.shaderDrawParameters != 0;
  info.pNext = &draw;
  const char* extensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, gpu.maintenance};
  maintenance = extra.swapchainMaintenance1 != 0;
  if (!maintenance)
    dynamic.pNext = nullptr;
  else
    khr_release = std::strcmp(gpu.maintenance, VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME) == 0;
  if (gpu.swapchain) {
    info.enabledExtensionCount = maintenance ? 2 : 1;
    info.ppEnabledExtensionNames = extensions;
  }
  info.queueCreateInfoCount = 1;
  info.pQueueCreateInfos = &family;
  return gpu.functions.vkCreateDevice(gpu.physical, &info, nullptr, &created);
}

progress native_task::initialize() {
  if (!selected) {
    selected = std::make_shared<selection>();
    return choose(*selected, desc, requested);
  }
  auto& gpu = *selected;
  if (!meets_limits(gpu.limits, desc.required_limits))
    return {{}, caors::errc::unsupported, request_stage::device, gpu.limits};
  if (!matches(gpu, requested))
    return {{}, caors::errc::unsupported, request_stage::device};
  VkDevice created{};
  if (create_device(created) != VK_SUCCESS)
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
  // 可选加速。创建失败时图形与计算仍可用空句柄正常创建。
  VkPipelineCacheCreateInfo cache_info{};
  cache_info.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
  VkPipelineCache created_cache{};
  if (functions.vkCreatePipelineCache(device, &cache_info, nullptr, &created_cache) == VK_SUCCESS)
    cache = created_cache;
  return {{}, {}, request_stage::device, gpu.limits};
}
native_task* prepare(device_desc desc, bool adapter_only, native_task* selected,
                     presentation requested, const std::shared_ptr<progress_channel>&) noexcept {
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
void dispose(native_task* task) noexcept { delete task; }

} // namespace granit::gpu::detail
