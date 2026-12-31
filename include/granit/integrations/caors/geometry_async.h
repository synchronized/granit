// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/integrations/caors/compound_async.h>
#include <granit/rendering/geometry_upload.h>
#include <granit/rendering/skin.h>

namespace granit::rendering {
/** 在设备执行器上移交请求，宿主仍须推进原实例。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, geometry_upload_request request) {
  return gpu::detail::compound_async::run<geometry, caors::error>(owner, std::move(request));
}
/** 在设备执行器上发布不可变姿态。取消不会撤回已接纳的工作。 */
inline auto caors_as_task(caors::scope& owner, palette_request request) {
  return gpu::detail::compound_async::run<joint_palette, caors::error>(owner, std::move(request));
}
/** 在设备执行器上按输入顺序发布整批姿态。 */
inline auto caors_as_task(caors::scope& owner, palette_batch_request request) {
  return gpu::detail::compound_async::run<caors::vector<joint_palette>, caors::error>(
      owner, std::move(request));
}
/** 在设备执行器上等到上传接纳，消费约束见 gpu::queued。 */
inline auto caors_as_queued_task(caors::scope& owner, palette_batch_request request) {
  return gpu::detail::compound_async::run<gpu::queued<caors::vector<joint_palette>>, caors::error,
                                          true>(owner, std::move(request));
}
/** 在设备执行器上等到上传接纳，消费约束见 gpu::queued。 */
inline auto caors_as_queued_task(caors::scope& owner, palette_request request) {
  return gpu::detail::compound_async::run<gpu::queued<joint_palette>, caors::error, true>(
      owner, std::move(request));
}
/** 在设备执行器上等到上传接纳，消费约束见 gpu::queued。 */
inline auto caors_as_queued_task(caors::scope& owner, geometry_upload_request request) {
  return gpu::detail::compound_async::run<gpu::queued<geometry>, caors::error, true>(
      owner, std::move(request));
}
/** 在设备执行器上等待顶点动画上传完成。 */
inline auto caors_as_task(caors::scope& owner, vertex_animation_request request) {
  return gpu::detail::compound_async::run<geometry, caors::error>(owner, std::move(request));
}
/** 在设备执行器上等待接纳，消费约束见 gpu::queued。 */
inline auto caors_as_queued_task(caors::scope& owner, vertex_animation_request request) {
  return gpu::detail::compound_async::run<gpu::queued<geometry>, caors::error, true>(
      owner, std::move(request));
}
/** 在设备执行器上等待网格动画上传完成。 */
inline auto caors_as_task(caors::scope& owner, mesh_animation_request request) {
  return gpu::detail::compound_async::run<mesh, caors::error>(owner, std::move(request));
}
/** 在设备执行器上等待接纳，消费约束见 gpu::queued。 */
inline auto caors_as_queued_task(caors::scope& owner, mesh_animation_request request) {
  return gpu::detail::compound_async::run<gpu::queued<mesh>, caors::error, true>(
      owner, std::move(request));
}
} // namespace granit::rendering
