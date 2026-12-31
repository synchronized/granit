// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <granit/rendering/draw.h>

namespace granit::rendering::detail {
// 仅显式面向依赖世界矩阵的手性。双精度中间值避免小缩放的三阶乘积下溢。
inline gpu::raster_state surface_raster(surface_sidedness mode,
                                        const caors::math::mat4_t<float>& m) noexcept {
  if (mode == surface_sidedness::unchanged)
    return {};
  auto minor = [&](int a, int b) { return double(m[1][a]) * m[2][b] - double(m[2][a]) * m[1][b]; };
  auto det = m[0][0] * minor(1, 2) + m[0][1] * minor(2, 0) + m[0][2] * minor(0, 1);
  return {.cull =
              mode == surface_sidedness::single_sided ? gpu::cull_mode::back : gpu::cull_mode::none,
          .front = det < 0 ? gpu::front_face::clockwise : gpu::front_face::counter_clockwise};
}

// 标准效果只能重排或裁剪自有的列表副本。
struct draw_list_access {
  // 仅无混合透明包时输出可供原顺序使用的批次。跨帧只保留范围，不持有资源。
  static scene_result<draw_list> collect(const gpu::device&, const visibility&,
                                         caors::vector<draw_batch>*);
  static caors::vector<draw_packet>& packets(draw_list& list) { return list.packets_; }
};
} // namespace granit::rendering::detail
