// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/compound_async.h>
#include <granit/rendering/material.h>

namespace granit::rendering {
/** 在设备执行器上移交请求，宿主仍须推进原实例。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, draw_pipeline_request request) {
  return gpu::detail::compound_async::run<gpu::graphics_pipeline, material_issue>(
      owner, std::move(request));
}
/** 在设备执行器上移交请求，宿主仍须推进原实例。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, prepared_material request) {
  return gpu::detail::compound_async::run<prepared_material, material_issue>(owner,
                                                                             std::move(request));
}
} // namespace granit::rendering
