// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "bindings.h"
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

namespace {
VkResult allocate_memory(native_task& task, VkMemoryRequirements req,
                         VkDeviceMemory& memory) noexcept {
  auto& f = task.functions;
  VkResult result{};
  VkPhysicalDeviceMemoryProperties props{};
  task.selected->functions.vkGetPhysicalDeviceMemoryProperties(task.selected->physical, &props);
  VkMemoryAllocateInfo alloc{};
  alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  alloc.allocationSize = req.size;
  for (std::uint32_t i = 0; i < props.memoryTypeCount; ++i) {
    if (!(req.memoryTypeBits & (1u << i)) ||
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
  return VK_ERROR_OUT_OF_DEVICE_MEMORY;
}

struct image_allocation final : native_resource {
  native_task& task;
  VkImage handle{};
  VkDeviceMemory memory{};
  explicit image_allocation(native_task& owner) : task(owner) {}
  ~image_allocation() override {
    auto& f = task.functions;
    if (handle)
      f.vkDestroyImage(task.device, handle, nullptr);
    if (memory)
      f.vkFreeMemory(task.device, memory, nullptr);
  }
  VkResult init(texture_desc d) noexcept {
    auto& f = task.functions;
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8G8B8A8_UNORM;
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
  ~allocation() override {
    auto& f = task.functions;
    if (handle)
      f.vkDestroyBuffer(task.device, handle, nullptr);
    if (memory)
      f.vkFreeMemory(task.device, memory, nullptr);
  }
  VkResult init(buffer_desc desc) noexcept {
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
    result = allocate_memory(task, req, memory);
    if (result != VK_SUCCESS)
      return result;
    return f.vkBindBufferMemory(task.device, handle, memory, 0);
  }
};
}
namespace {
native_resource* finish(native_resource* out, VkResult result) noexcept {
  if (result == VK_ERROR_FORMAT_NOT_SUPPORTED)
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
native_resource* create_buffer(native_task& task, buffer_desc desc) noexcept {
  auto* out = new (std::nothrow) allocation(task);
  if (!out)
    return nullptr;
  auto result = out->init(desc);
  return finish(out, result);
}
native_resource* create_texture(native_task& task, texture_desc d) noexcept {
  auto* out = new (std::nothrow) image_allocation(task);
  return out ? finish(out, out->init(d)) : nullptr;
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
  info.format = VK_FORMAT_R8G8B8A8_UNORM;
  info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, d.base_mip, d.mip_count, d.base_layer,
                           d.layer_count};
  VkImageView tmp{};
  auto result = task.functions.vkCreateImageView(task.device, &info, nullptr, &tmp);
  if (result == VK_SUCCESS)
    out->handle = tmp;
  return finish(out, result);
}

namespace {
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
  explicit module_allocation(native_task& owner) : task(owner) {}
  ~module_allocation() override {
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

void dispose(native_task* task) noexcept { delete task; }
} // namespace detail
} // namespace granit::gpu
