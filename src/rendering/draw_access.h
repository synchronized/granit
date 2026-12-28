// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/draw.h>

namespace granit::rendering::detail {
// 库内技术实现可读取绑定，并复用异步管线准备。
struct draw_access {
  // 状态与参数共享一个提交点。无设备时仅允许数值编辑。
  static material_result<void> edit(material_instance&, alpha_mode, surface_sidedness,
                                    std::span<const parameter_edit>, const gpu::device* = nullptr,
                                    std::span<const material_resources> = {},
                                    std::span<const parameter_id> = {});
  static void watch(draw_pipeline_request& request, gpu::detail::notification* waiter) noexcept {
    request.watch(waiter);
  }
  static std::span<const std::byte> constants(const material&) noexcept;
  static const gpu::reflected_entry* reflection(const material_template&) noexcept;
  static material_result<draw_pipeline_request>
  prepare(const gpu::device&, std::optional<material>, const gpu::shader_artifact* vertex,
          std::string_view entry, gpu::texture_format, gpu::depth_state, gpu::bind_group_layout_ref,
          const gpu::shader_artifact&, const gpu::reflected_entry&, gpu::vertex_layout = {},
          gpu::blend_mode = {}, std::span<const gpu::bind_group_layout_ref> = {},
          gpu::graphics_specialization = {}, gpu::raster_state = {});
};
} // namespace granit::rendering::detail
