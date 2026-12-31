// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../../shared/cpu_profile.h"
#include "pipeline.h"
#include <caors/containers/vector.h>

namespace granit::gpu::detail {

binding_limits query_binding_limits(native_task& task) noexcept {
  auto& gpu = *task.selected;
  VkPhysicalDeviceProperties properties{};
  gpu.functions.vkGetPhysicalDeviceProperties(gpu.physical, &properties);
  auto& p = properties.limits;
  binding_limits caps;
  caps.pipeline.graphics = task.rendering;
  caps.pipeline.depth_bias_clamp = task.rendering && task.depth_bias_clamp;
  caps.pipeline.driver_cache = task.cache != VK_NULL_HANDLE;
  std::copy_n(p.maxComputeWorkGroupCount, 3, caps.pipeline.max_workgroups);
  caps.groups = p.maxBoundDescriptorSets;
  caps.pipeline.max_bind_groups = caps.groups;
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
  case binding_kind::texture:
    return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
  case binding_kind::sampler:
    return VK_DESCRIPTOR_TYPE_SAMPLER;
  }
  return VK_DESCRIPTOR_TYPE_MAX_ENUM;
}

}
VkResult binding_allocation::init_layout(const binding_data& data) {
  caors::vector<VkDescriptorSetLayoutBinding> fields;
  for (auto& field : data.fields) {
    VkShaderStageFlags stages{};
    if (field.visibility.contains(shader_stage::vertex))
      stages |= VK_SHADER_STAGE_VERTEX_BIT;
    if (field.visibility.contains(shader_stage::fragment))
      stages |= VK_SHADER_STAGE_FRAGMENT_BIT;
    if (field.visibility.contains(shader_stage::compute))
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
VkResult binding_allocation::init_pipeline(const binding_data& data) {
  caors::vector<VkDescriptorSetLayout> groups;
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
VkResult binding_allocation::init_group(const resource_record& record) {
  GRANIT_PROFILE_DETAIL("gpu.vk.create_group");
  auto& fields = record.parent->bindings->fields;
  auto& data = *record.bindings;
  caors::vector<VkDescriptorPoolSize> sizes;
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
  caors::vector<VkDescriptorBufferInfo> buffer_infos(fields.size());
  caors::vector<VkDescriptorImageInfo> images(fields.size());
  caors::vector<VkWriteDescriptorSet> writes(fields.size());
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
    } else if (fields[i].kind == binding_kind::texture) {
      images[i].imageView = static_cast<view_allocation&>(obj).handle;
      images[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      write.pImageInfo = &images[i];
    } else {
      buffer_infos[i] = {static_cast<allocation&>(obj).handle, entry.offset, entry.size};
      write.pBufferInfo = &buffer_infos[i];
    }
  }
  if (!writes.empty())
    f.vkUpdateDescriptorSets(task.device, static_cast<std::uint32_t>(writes.size()), writes.data(),
                             0, nullptr);
  return VK_SUCCESS;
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

} // namespace granit::gpu::detail
