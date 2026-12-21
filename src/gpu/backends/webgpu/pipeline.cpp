// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "pipeline.h"

namespace granit::gpu::detail {

namespace {
struct module_allocation final : native_resource {
  WGPUShaderModule handle{};
  ~module_allocation() override {
    if (handle)
      wgpuShaderModuleRelease(handle);
  }
};
}
caors::errc import_driver_cache(native_task&, std::span<const std::byte>) noexcept {
  return caors::errc::unsupported;
}
caors::result<caors::byte_buffer> export_driver_cache(native_task&) noexcept {
  return caors::unexpected{caors::error{caors::errc::unsupported}};
}
shader_format shader_target() noexcept { return shader_format::wgsl; }
native_resource* create_shader(native_task& task, shader_code code) noexcept {
  auto* out = new (std::nothrow) module_allocation;
  if (!out)
    return nullptr;
  auto source = WGPU_SHADER_SOURCE_WGSL_INIT;
  source.code = {static_cast<const char*>(code.data()), static_cast<std::size_t>(code.count())};
  auto info = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  info.nextInChain = &source.chain;
  checked_create(task, out, [&] { return wgpuDeviceCreateShaderModule(task.device, &info); });
  if (!out->handle)
    return out;
  // 编译诊断和错误作用域可乱序返回，只复制首个错误位置。
  auto cb = WGPU_COMPILATION_INFO_CALLBACK_INFO_INIT;
  cb.mode = WGPUCallbackMode_AllowProcessEvents;
  cb.userdata1 = out;
  cb.callback = [](WGPUCompilationInfoRequestStatus status, const WGPUCompilationInfo* report,
                   void* data, void*) {
    auto& value = *static_cast<module_allocation*>(data);
    if (status != WGPUCompilationInfoRequestStatus_Success || !report)
      value.code = caors::errc::backend_failure;
    else
      for (std::size_t i = 0; i < report->messageCount; ++i) {
        const auto& msg = report->messages[i];
        if (msg.type != WGPUCompilationMessageType_Error)
          continue;
        value.issue = request_issue::invalid_shader;
        value.code = caors::errc::backend_failure;
        value.line = msg.lineNum;
        value.column = msg.linePos;
        break;
      }
    --value.pending;
  };
  ++out->pending;
  if (!wgpuShaderModuleGetCompilationInfo(out->handle, cb).id) {
    --out->pending;
    out->code = caors::errc::backend_failure;
  }
  return out;
}

binding_limits query_binding_limits(native_task& task) noexcept { return task.caps; }
namespace {
WGPUBindGroupLayout get_layout(const retained& record) noexcept {
  return static_cast<group_layout&>(*record->native).handle;
}
}
native_resource* create_bindings(native_task& task, const resource_record& record) {
  auto& data = *record.bindings;
  if (record.kind == request_stage::bind_group_layout) {
    std::vector<WGPUBindGroupLayoutEntry> fields;
    for (auto& field : data.fields) {
      auto item = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
      item.binding = field.binding;
      if (field.visibility.contains(shader_stage::vertex))
        item.visibility |= WGPUShaderStage_Vertex;
      if (field.visibility.contains(shader_stage::fragment))
        item.visibility |= WGPUShaderStage_Fragment;
      if (field.visibility.contains(shader_stage::compute))
        item.visibility |= WGPUShaderStage_Compute;
      if (field.kind == binding_kind::texture_2d) {
        item.texture.sampleType = WGPUTextureSampleType_Float;
        item.texture.viewDimension = WGPUTextureViewDimension_2D;
      } else if (field.kind == binding_kind::sampler)
        item.sampler.type = WGPUSamplerBindingType_Filtering;
      else {
        item.buffer.type =
            field.kind == binding_kind::uniform_buffer   ? WGPUBufferBindingType_Uniform
            : field.kind == binding_kind::storage_buffer ? WGPUBufferBindingType_Storage
                                                         : WGPUBufferBindingType_ReadOnlyStorage;
        item.buffer.hasDynamicOffset = field.dynamic;
        item.buffer.minBindingSize = field.min_size;
      }
      fields.push_back(item);
    }
    auto info = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    info.entryCount = fields.size();
    info.entries = fields.data();
    return checked_create(task, new group_layout,
                          [&] { return wgpuDeviceCreateBindGroupLayout(task.device, &info); });
  }
  if (record.kind == request_stage::pipeline_layout) {
    std::vector<WGPUBindGroupLayout> groups;
    for (auto& layout : data.dependencies)
      groups.push_back(get_layout(layout));
    auto info = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    info.bindGroupLayoutCount = groups.size();
    info.bindGroupLayouts = groups.data();
    return checked_create(task, new pipeline_object,
                          [&] { return wgpuDeviceCreatePipelineLayout(task.device, &info); });
  }
  std::vector<WGPUBindGroupEntry> entries;
  for (std::size_t i = 0; i < data.entries.size(); ++i) {
    auto& entry = data.entries[i];
    auto& obj = *data.dependencies[i];
    auto item = WGPU_BIND_GROUP_ENTRY_INIT;
    item.binding = entry.number;
    if (obj.kind == request_stage::sampler)
      item.sampler = static_cast<sampler_allocation&>(*obj.native).handle;
    else if (obj.kind == request_stage::texture_view)
      item.textureView = static_cast<view_allocation&>(*obj.native).handle;
    else {
      item.buffer = static_cast<allocation&>(*obj.native).handle;
      item.offset = entry.offset;
      item.size = entry.size;
    }
    entries.push_back(item);
  }
  auto info = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  info.layout = get_layout(record.parent);
  info.entryCount = entries.size();
  info.entries = entries.data();
  return checked_create(task, new group_object,
                        [&] { return wgpuDeviceCreateBindGroup(task.device, &info); });
}

namespace {
template <class Object, class Handle>
void pipeline_ready(WGPUCreatePipelineAsyncStatus status, Handle handle, WGPUStringView, void* data,
                    void*) {
  auto& out = *static_cast<Object*>(data);
  out.handle = handle;
  if (status != WGPUCreatePipelineAsyncStatus_Success || !handle)
    out.code = status == WGPUCreatePipelineAsyncStatus_ValidationError
                   ? caors::errc::invalid_argument
                   : caors::errc::backend_failure;
  out.pending = 0;
}
template <class Object, class Callback, class Start>
native_resource* start_pipeline(Callback callback, Start start) {
  auto* out = new Object;
  callback.mode = WGPUCallbackMode_AllowProcessEvents;
  callback.userdata1 = out;
  callback.callback = pipeline_ready<Object, decltype(out->handle)>;
  out->pending = 1;
  if (!start(callback).id) {
    out->pending = 0;
    out->code = caors::errc::backend_failure;
  }
  return out;
}
}
native_resource* create_pipeline(native_task& task, const resource_record& record,
                                 const resource_params& params) {
  const auto& deps = record.bindings->dependencies;
  auto layout = static_cast<pipeline_object&>(*deps[0]->native).handle;
  auto module = [&](unsigned i) {
    return static_cast<module_allocation&>(*deps[i]->native).handle;
  };
  WGPUStringView entry{params.entry.name.data(), params.entry.name.size()};
  if (record.kind == request_stage::compute_pipeline) {
    auto info = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    info.layout = layout;
    info.compute.module = module(1);
    info.compute.entryPoint = entry;
    using object = binding_allocation<WGPUComputePipeline, wgpuComputePipelineRelease>;
    auto callback = WGPU_CREATE_COMPUTE_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
    return start_pipeline<object>(callback, [&](auto cb) {
      return wgpuDeviceCreateComputePipelineAsync(task.device, &info, cb);
    });
  }
  auto target = WGPU_COLOR_TARGET_STATE_INIT;
  target.format = color_format(params.color);
  auto blend = WGPU_BLEND_STATE_INIT;
  if (params.blend != blend_mode::replace) {
    blend.color.srcFactor =
        params.blend == blend_mode::source_over ? WGPUBlendFactor_SrcAlpha : WGPUBlendFactor_One;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.color.dstFactor = blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.color.operation = blend.alpha.operation = WGPUBlendOperation_Add;
    target.blend = &blend;
  }
  auto fragment = WGPU_FRAGMENT_STATE_INIT;
  fragment.module = module(2);
  fragment.entryPoint = {params.fragment.name.data(), params.fragment.name.size()};
  if (params.color != texture_format::none) {
    fragment.targetCount = 1;
    fragment.targets = &target;
  }
  auto info = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  info.layout = layout;
  info.vertex.module = module(1);
  info.vertex.entryPoint = entry;
  // 带数字 ID 的 WGSL override 使用十进制键。键字符串保留至异步创建调用返回。
  std::vector<std::string> keys[2];
  std::vector<WGPUConstantEntry> entries[2];
  auto specialize = [&](unsigned i, auto& stage) {
    auto& constants = record.bindings->pipeline->constants[i];
    keys[i].reserve(constants.size());
    for (auto c : constants) {
      auto& key = keys[i].emplace_back(std::to_string(c.id));
      auto item = WGPU_CONSTANT_ENTRY_INIT;
      item.key = {key.data(), key.size()};
      item.value = c.value;
      entries[i].push_back(item);
    }
    stage.constantCount = entries[i].size();
    stage.constants = entries[i].data();
  };
  specialize(0, info.vertex);
  specialize(1, fragment);
  WGPUVertexBufferLayout streams[8]{};
  WGPUVertexAttribute attrs[16]{};
  constexpr WGPUVertexFormat formats[] = {WGPUVertexFormat_Float32, WGPUVertexFormat_Float32x2,
                                          WGPUVertexFormat_Float32x3, WGPUVertexFormat_Float32x4,
                                          WGPUVertexFormat_Unorm8x4};
  std::size_t used = 0;
  for (auto& s : params.vertices.streams) {
    auto slot = info.vertex.bufferCount++;
    auto& stream = streams[slot];
    stream = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
    stream.arrayStride = s.stride;
    stream.stepMode = s.per_instance ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
    stream.attributes = attrs + used;
    for (auto& a : params.vertices.attributes) {
      if (a.stream != slot)
        continue;
      auto& attr = attrs[used++];
      attr = WGPU_VERTEX_ATTRIBUTE_INIT;
      attr.offset = a.offset;
      attr.shaderLocation = a.location;
      attr.format = formats[static_cast<unsigned>(a.format)];
      ++stream.attributeCount;
    }
  }
  info.vertex.buffers = streams;
  info.fragment = &fragment;
  auto z = WGPU_DEPTH_STENCIL_STATE_INIT;
  if (params.depth.compare != compare_mode::disabled) {
    constexpr WGPUCompareFunction operations[] = {
        WGPUCompareFunction_Undefined, WGPUCompareFunction_Never,
        WGPUCompareFunction_Less,      WGPUCompareFunction_Equal,
        WGPUCompareFunction_LessEqual, WGPUCompareFunction_Greater,
        WGPUCompareFunction_NotEqual,  WGPUCompareFunction_GreaterEqual,
        WGPUCompareFunction_Always};
    z.format = WGPUTextureFormat_Depth32Float;
    z.depthCompare = operations[static_cast<unsigned>(params.depth.compare)];
    z.depthWriteEnabled = params.depth.write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    info.depthStencil = &z;
  }
  info.primitive.topology = WGPUPrimitiveTopology_TriangleList;
  using object = binding_allocation<WGPURenderPipeline, wgpuRenderPipelineRelease>;
  auto callback = WGPU_CREATE_RENDER_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
  return start_pipeline<object>(callback, [&](auto cb) {
    return wgpuDeviceCreateRenderPipelineAsync(task.device, &info, cb);
  });
}

void name_object(native_task&, resource_record& r, const char* label) noexcept {
  using compute_object = binding_allocation<WGPUComputePipeline, wgpuComputePipelineRelease>;
  using graphics_object = binding_allocation<WGPURenderPipeline, wgpuRenderPipelineRelease>;
  WGPUStringView text{label, WGPU_STRLEN};
  switch (r.kind) {
  case request_stage::buffer:
    return wgpuBufferSetLabel(static_cast<allocation&>(*r.native).handle, text);
  case request_stage::texture:
    return wgpuTextureSetLabel(static_cast<image_allocation&>(*r.native).handle, text);
  case request_stage::texture_view:
    return wgpuTextureViewSetLabel(static_cast<view_allocation&>(*r.native).handle, text);
  case request_stage::shader_module:
    return wgpuShaderModuleSetLabel(static_cast<module_allocation&>(*r.native).handle, text);
  case request_stage::graphics_pipeline:
    return wgpuRenderPipelineSetLabel(static_cast<graphics_object&>(*r.native).handle, text);
  case request_stage::compute_pipeline:
    return wgpuComputePipelineSetLabel(static_cast<compute_object&>(*r.native).handle, text);
  default:
    return;
  }
}
} // namespace granit::gpu::detail
