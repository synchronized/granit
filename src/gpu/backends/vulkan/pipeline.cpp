// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "pipeline.h"
#include "../../../formats/shader/shader_access.h"
#include "../../../formats/shader/spirv_storage.h"
#include <algorithm>
#include <spirv_reflect.h>

namespace granit::gpu::detail {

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
shader_format shader_target() noexcept { return shader_access::spirv_format; }
native_resource* create_shader(native_task& task, shader_code code) noexcept {
  auto* out = new (std::nothrow) module_allocation(task);
  if (!out)
    return nullptr;
  VkShaderModuleCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize = static_cast<std::size_t>(code.count()) * sizeof(std::uint32_t);
  info.pCode = static_cast<const std::uint32_t*>(code.data());
  auto reflection = spvReflectCreateShaderModule2(SPV_REFLECT_MODULE_FLAG_NO_COPY, info.codeSize,
                                                  info.pCode, &out->reflection);
  if (reflection != SPV_REFLECT_RESULT_SUCCESS) {
    out->code = reflection == SPV_REFLECT_RESULT_ERROR_ALLOC_FAILED ? caors::errc::out_of_memory
                                                                    : caors::errc::unsupported;
    return out;
  }
  out->reflected = true;
  if (!task.draw_parameters) {
    for (std::uint32_t i = 0; i < out->reflection.capability_count; ++i) {
      if (out->reflection.capabilities[i].value == SpvCapabilityDrawParameters) {
        out->code = caors::errc::unsupported;
        return out;
      }
    }
  }
  VkShaderModule module{};
  auto result = task.functions.vkCreateShaderModule(task.device, &info, nullptr, &module);
  if (result == VK_SUCCESS)
    out->handle = module;
  return finish(out, result);
}
namespace {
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
    if (stage == shader_stage::vertex && !uniform && readonly) {
      if (auto stride = granit::detail::object_stride(b)) {
        req.min_size = stride;
        break;
      }
    }
    // 运行时数组至少绑定一个完整元素，实际元素数由分派时的绑定范围决定。
    if (stage == shader_stage::compute) {
      if (auto stride = granit::detail::runtime_storage_stride(b)) {
        req.min_size = stride;
        break;
      }
    }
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
    // 普通 Texture2D 也允许 Depth=2（未指明）。只有 1 明确声明深度图。
    if (b.image.dim != SpvDim2D || b.image.arrayed || b.image.ms || b.image.depth == 1)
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
                 const VkPhysicalDeviceLimits& caps, vertex_layout vertices,
                 const SpvReflectEntryPoint* producer, bool depth_only) {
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
  // 顶点输入与布局逐位置核对，片元输入必须能由同一管线的顶点阶段提供。
  for (unsigned i = 0; i < entry.input_variable_count; ++i) {
    auto& v = *entry.input_variables[i];
    if (v.decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN)
      continue;
    if (v.member_count || v.array.dims_count || v.numeric.matrix.column_count ||
        v.format == SPV_REFLECT_FORMAT_UNDEFINED)
      return false;
    if (stage == shader_stage::vertex) {
      auto it = std::ranges::find(vertices.attributes, v.location, &vertex_attribute::location);
      constexpr SpvReflectFormat formats[] = {
          SPV_REFLECT_FORMAT_R32_SFLOAT, SPV_REFLECT_FORMAT_R32G32_SFLOAT,
          SPV_REFLECT_FORMAT_R32G32B32_SFLOAT, SPV_REFLECT_FORMAT_R32G32B32A32_SFLOAT,
          SPV_REFLECT_FORMAT_R32G32B32A32_SFLOAT};
      if (it == vertices.attributes.end() || formats[static_cast<unsigned>(it->format)] != v.format)
        return false;
    } else {
      if (!producer)
        return false;
      bool found = false;
      for (unsigned j = 0; j < producer->output_variable_count; ++j) {
        auto& out = *producer->output_variables[j];
        if (!(out.decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN) &&
            out.location == v.location && out.format == v.format && !out.member_count &&
            !out.array.dims_count && !out.numeric.matrix.column_count)
          found = true;
      }
      if (!found)
        return false;
    }
  }
  if (stage == shader_stage::fragment && depth_only)
    return entry.output_variable_count == 0;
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
VkResult graphics(native_task& task, vertex_layout input, depth_state depth, blend_mode mode,
                  VkFormat format, VkPipelineLayout layout,
                  const VkPipelineShaderStageCreateInfo* stages, VkPipeline& result) {
  if (mode != blend_mode::replace) {
    VkFormatProperties props{};
    task.selected->functions.vkGetPhysicalDeviceFormatProperties(task.selected->physical, format,
                                                                 &props);
    if (!(props.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT))
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
  }
  VkPipelineVertexInputStateCreateInfo vertex{};
  vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkVertexInputBindingDescription streams[8]{};
  VkVertexInputAttributeDescription fields[16]{};
  constexpr VkFormat formats[] = {VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT,
                                  VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
                                  VK_FORMAT_R8G8B8A8_UNORM};
  for (auto& s : input.streams) {
    auto slot = vertex.vertexBindingDescriptionCount++;
    streams[slot] = {slot, s.stride,
                     s.per_instance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
  }
  for (auto& a : input.attributes)
    fields[vertex.vertexAttributeDescriptionCount++] = {
        a.location, a.stream, formats[static_cast<unsigned>(a.format)], a.offset};
  vertex.pVertexBindingDescriptions = streams;
  vertex.pVertexAttributeDescriptions = fields;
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
  if (mode != blend_mode::replace) {
    color.blendEnable = VK_TRUE;
    color.srcColorBlendFactor =
        mode == blend_mode::source_over ? VK_BLEND_FACTOR_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
    color.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    color.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    color.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  }
  VkPipelineColorBlendStateCreateInfo blend{};
  blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  blend.attachmentCount = format == VK_FORMAT_UNDEFINED ? 0u : 1u;
  blend.pAttachments = &color;
  VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};
  dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount = 2;
  dynamic.pDynamicStates = states;
  VkPipelineRenderingCreateInfo rendering{};
  rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
  rendering.colorAttachmentCount = blend.attachmentCount;
  rendering.pColorAttachmentFormats = &format;
  VkGraphicsPipelineCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  VkPipelineDepthStencilStateCreateInfo z{};
  if (depth.compare != compare_mode::disabled) {
    constexpr VkCompareOp operations[] = {
        VK_COMPARE_OP_NEVER,         VK_COMPARE_OP_NEVER,
        VK_COMPARE_OP_LESS,          VK_COMPARE_OP_EQUAL,
        VK_COMPARE_OP_LESS_OR_EQUAL, VK_COMPARE_OP_GREATER,
        VK_COMPARE_OP_NOT_EQUAL,     VK_COMPARE_OP_GREATER_OR_EQUAL,
        VK_COMPARE_OP_ALWAYS};
    rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    z.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    z.depthTestEnable = VK_TRUE;
    z.depthWriteEnable = depth.write;
    z.depthCompareOp = operations[static_cast<unsigned>(depth.compare)];
    info.pDepthStencilState = &z;
  }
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
  return task.functions.vkCreateGraphicsPipelines(task.device, task.cache, 1, &info, nullptr,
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
  const SpvReflectEntryPoint* producer = nullptr;
  VkPipelineShaderStageCreateInfo stages[2]{};
  VkSpecializationInfo specialization[2]{};
  std::vector<VkSpecializationMapEntry> maps[2];
  std::vector<std::int32_t> values[2];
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
    auto& constants = record.bindings->pipeline->constants[i];
    if (!constants.empty()) {
      // 驱动可能忽略未知 ID。先核对模块声明，再传递紧密排列的值。
      auto& reflection = module.reflection;
      for (auto c : constants) {
        bool valid = false;
        for (std::uint32_t j = 0; j < reflection.spec_constant_count; ++j) {
          auto& spec = reflection.spec_constants[j];
          if (spec.constant_id != c.id)
            continue;
          auto* type = spec.type_description;
          valid = type && type->op == SpvOpTypeInt && type->traits.numeric.scalar.width == 32 &&
                  type->traits.numeric.scalar.signedness == 1;
          break;
        }
        if (!valid) {
          out->code = caors::errc::invalid_argument;
          return out.release();
        }
        auto offset = static_cast<std::uint32_t>(values[i].size() * sizeof(c.value));
        maps[i].push_back({c.id, offset, sizeof(c.value)});
        values[i].push_back(c.value);
      }
      specialization[i] = {static_cast<std::uint32_t>(maps[i].size()), maps[i].data(),
                           values[i].size() * sizeof(std::int32_t), values[i].data()};
      info.pSpecializationInfo = &specialization[i];
    }
    bool found = false;
    for (unsigned j = 0; j < module.reflection.entry_point_count; ++j) {
      auto& entry = module.reflection.entry_points[j];
      if (static_cast<unsigned>(entry.shader_stage) == static_cast<unsigned>(info.stage) &&
          names[i] == entry.name) {
        found = check_entry(entry, *deps[0]->bindings, stage, properties.limits, params.vertices,
                            producer, params.color == texture_format::none);
        if (stage == shader_stage::vertex)
          producer = &entry;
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
    result = task.functions.vkCreateComputePipelines(task.device, task.cache, 1, &info, nullptr,
                                                     &out->handle);
  } else
    result = graphics(task, params.vertices, params.depth, params.blend,
                      params.color == texture_format::none ? VK_FORMAT_UNDEFINED
                                                           : color_format(params.color),
                      layout, stages, out->handle);
  return finish(out.release(), result);
}

void name_object(native_task& task, resource_record& r, const char* label) noexcept {
  switch (r.kind) {
  case request_stage::buffer:
    return debug_object(task, static_cast<allocation&>(*r.native).handle, VK_OBJECT_TYPE_BUFFER,
                        label);
  case request_stage::texture:
    return debug_object(task, static_cast<image_allocation&>(*r.native).handle,
                        VK_OBJECT_TYPE_IMAGE, label);
  case request_stage::texture_view:
    return debug_object(task, static_cast<view_allocation&>(*r.native).handle,
                        VK_OBJECT_TYPE_IMAGE_VIEW, label);
  case request_stage::shader_module:
    return debug_object(task, static_cast<module_allocation&>(*r.native).handle,
                        VK_OBJECT_TYPE_SHADER_MODULE, label);
  case request_stage::graphics_pipeline:
  case request_stage::compute_pipeline:
    return debug_object(task, static_cast<pipeline_allocation&>(*r.native).handle,
                        VK_OBJECT_TYPE_PIPELINE, label);
  default:
    return;
  }
}
} // namespace granit::gpu::detail
