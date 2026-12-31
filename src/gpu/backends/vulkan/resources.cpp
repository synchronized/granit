// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "resources.h"
#include "../../../shared/cpu_profile.h"

namespace granit::gpu::detail {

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
}
namespace {
VkImageCreateInfo image_info(texture_desc d) noexcept {
  VkImageCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  if (d.cube_compatible)
    info.flags |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
  info.imageType = VK_IMAGE_TYPE_2D;
  const auto format =
      d.format == texture_format::depth32_float ? VK_FORMAT_D32_SFLOAT : color_format(d.format);
  info.format = format;
  info.extent = {d.width, d.height, 1};
  info.mipLevels = d.mip_levels;
  info.arrayLayers = d.layers;
  info.samples = VK_SAMPLE_COUNT_1_BIT;
  auto used = [&](texture_usage u) { return (d.usage | u) == d.usage; };
  if (used(texture_usage::render_attachment))
    info.usage |= format == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                                 : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if (used(texture_usage::sampled))
    info.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
  if (used(texture_usage::copy_src))
    info.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if (used(texture_usage::copy_dst))
    info.usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  return info;
}
} // namespace

caors::errc check_image(native_task& task, texture_desc d) noexcept {
  if (format_info(d.format).compressed) {
    if ((d.usage | texture_usage::render_attachment) == d.usage)
      return caors::errc::unsupported;
    auto family = compression_of(d.format);
    bool available = (family == compression_family::bc && task.bc) ||
                     (family == compression_family::astc && task.astc) ||
                     (family == compression_family::etc2 && task.etc2);
    if (!available)
      return caors::errc::unsupported;
  }
  const auto info = image_info(d);
  auto& gpu = *task.selected;
  if (is_depth_format(d.format) && (d.usage | texture_usage::sampled) == d.usage) {
    VkFormatProperties3 features{};
    features.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3;
    VkFormatProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2;
    props.pNext = &features;
    gpu.functions.vkGetPhysicalDeviceFormatProperties2(gpu.physical, info.format, &props);
    if (!(features.optimalTilingFeatures & VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT))
      return caors::errc::unsupported;
  }
  VkImageFormatProperties limits{};
  auto result = gpu.functions.vkGetPhysicalDeviceImageFormatProperties(
      gpu.physical, info.format, info.imageType, info.tiling, info.usage, info.flags, &limits);
  if (result == VK_ERROR_FORMAT_NOT_SUPPORTED)
    return caors::errc::unsupported;
  if (result != VK_SUCCESS)
    return caors::errc::backend_failure;
  if (!(limits.sampleCounts & VK_SAMPLE_COUNT_1_BIT) || d.width > limits.maxExtent.width ||
      d.height > limits.maxExtent.height || d.layers > limits.maxArrayLayers ||
      d.mip_levels > limits.maxMipLevels)
    return caors::errc::unsupported;
  return caors::errc::success;
}

texture_format_caps format_caps(native_task& task, texture_format format) noexcept {
  texture_format_caps caps{};
  texture_desc desc{1, 1, 1, 1, format, texture_usage::render_attachment};
  if (check_image(task, desc) == caors::errc::success) {
    caps.usage = desc.usage;
    caps.sample_counts = 1;
  }
  if (is_depth_format(format)) {
    desc.usage = texture_usage::sampled;
    caps.comparison = check_image(task, desc) == caors::errc::success;
    if (caps.comparison)
      caps.usage = caps.usage | desc.usage;
    return caps;
  }
  VkFormatProperties props{};
  auto& gpu = *task.selected;
  gpu.functions.vkGetPhysicalDeviceFormatProperties(gpu.physical, color_format(format), &props);
  const auto features = props.optimalTilingFeatures;
  caps.blendable = caps.sample_counts && (features & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT);
  for (auto usage : {texture_usage::sampled, texture_usage::copy_src, texture_usage::copy_dst}) {
    desc.usage = usage;
    if (check_image(task, desc) != caors::errc::success)
      continue;
    caps.usage = caps.usage | usage;
    if (usage == texture_usage::sampled)
      caps.filterable = (features & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
  }
  return caps;
}

VkResult image_allocation::init(texture_desc d, memory_account& account) noexcept {
  GRANIT_PROFILE_DETAIL("gpu.vk.create_image");
  auto& f = task.functions;
  const auto info = image_info(d);
  format = info.format;
  VkImage tmp{};
  auto result = f.vkCreateImage(task.device, &info, nullptr, &tmp);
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
caors::errc allocation::begin_map(std::byte*& ptr) noexcept {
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
caors::errc allocation::end_map(bool flush) noexcept {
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
VkResult allocation::init(buffer_desc desc, memory_account& account, VkMemoryPropertyFlags required,
                          bool page) noexcept {
  GRANIT_PROFILE_DETAIL("gpu.vk.create_buffer");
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
  if ((desc.usage | buffer_usage::vertex) == desc.usage)
    info.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
  if ((desc.usage | buffer_usage::index) == desc.usage)
    info.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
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
  info.viewType = d.dimension == view_dimension::cube       ? VK_IMAGE_VIEW_TYPE_CUBE
                  : d.dimension == view_dimension::d2_array ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                                            : VK_IMAGE_VIEW_TYPE_2D;
  info.format = static_cast<image_allocation&>(image).format;
  info.subresourceRange = {static_cast<VkImageAspectFlags>(info.format == VK_FORMAT_D32_SFLOAT
                                                               ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                               : VK_IMAGE_ASPECT_COLOR_BIT),
                           d.base_mip, d.mip_count, d.base_layer, d.layer_count};
  VkImageView tmp{};
  auto result = task.functions.vkCreateImageView(task.device, &info, nullptr, &tmp);
  if (result == VK_SUCCESS)
    out->handle = tmp;
  return finish(out, result);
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
  info.minLod = d.min_lod;
  info.maxLod = d.max_lod;
  VkSampler tmp{};
  auto result = task.functions.vkCreateSampler(task.device, &info, nullptr, &tmp);
  if (result == VK_SUCCESS)
    out->handle = tmp;
  return finish(out, result);
}

} // namespace granit::gpu::detail
