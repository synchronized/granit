// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "shader.h"
#include "shader/formats/spirv.h"

namespace granit::gpu::detail {
module_allocation::~module_allocation() {
  if (reflected)
    spvReflectDestroyShaderModule(&reflection);
  if (handle)
    task.functions.vkDestroyShaderModule(task.device, handle, nullptr);
}

const shader_format_ops& target_shader_ops() noexcept {
  return shader_format_ops_v<shader_format::spirv>;
}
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
} // namespace granit::gpu::detail
