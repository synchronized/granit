// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/draw.h>

namespace granit::rendering::detail {
// 库内技术实现可重排自己的列表副本、读取绑定，并复用异步管线准备。
struct draw_access {
  static std::vector<draw_packet>& packets(draw_list& list) { return list.packets_; }
  static gpu::buffer_ref parameters(const material& m) { return m.parameters(); }
  static const gpu::reflected_entry* reflection(const material_template&) noexcept;
  static material_result<draw_pipeline_request>
  prepare(const gpu::device&, std::optional<material>, const gpu::shader_library&,
          std::string_view vertex, std::string_view entry, gpu::texture_format, gpu::depth_state,
          gpu::bind_group_layout_ref, const gpu::shader_artifact&, const gpu::reflected_entry&,
          gpu::vertex_layout = {}, gpu::blend_mode = {},
          std::span<const gpu::bind_group_layout_ref> = {}, gpu::graphics_specialization = {});
};
} // namespace granit::rendering::detail
