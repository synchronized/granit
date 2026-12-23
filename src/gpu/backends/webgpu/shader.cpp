// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "shader.h"
#include "shader/formats/wgsl.h"

namespace granit::gpu::detail {
module_allocation::~module_allocation() {
  if (handle)
    wgpuShaderModuleRelease(handle);
}

const shader_format_ops& target_shader_ops() noexcept {
  return shader_format_ops_v<shader_format::wgsl>;
}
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

} // namespace granit::gpu::detail
