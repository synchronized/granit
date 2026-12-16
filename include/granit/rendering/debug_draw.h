// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/canvas.h>
#include <variant>

namespace granit::rendering {
struct debug_point {
  float2 position{};
  float4 color{1, 1, 1, 1};
};
struct screen_line {
  debug_point from, to;
  float width = 1;
};
struct screen_triangle {
  debug_point a, b, c;
};
using screen_primitive = std::variant<screen_line, screen_triangle>;
enum class debug_issue { invalid_parameter, capacity };
template <class T> using debug_result = caors::result<T, debug_issue>;
/** 宿主逐帧构建，外部同步。容量按图元数计，跨帧显示由宿主重发。 */
class debug_list {
  std::size_t capacity_;
  std::vector<screen_primitive> screen_;

public:
  explicit debug_list(std::size_t capacity) : capacity_(capacity) {}
  /** 按顺序复制整批。失败不修改已接纳的图元。 */
  [[nodiscard]] debug_result<void> append(std::span<const screen_primitive>);
  /** 将逻辑坐标中的图元追加到 Canvas。零长度线段不生成几何，不消耗列表。 */
  [[nodiscard]] debug_result<void> append_screen_to(canvas_list&,
                                                    std::optional<canvas_rect> clip = {}) const;
  [[nodiscard]] std::size_t size() const noexcept { return screen_.size(); }
  void clear() noexcept { screen_.clear(); }
};
} // namespace granit::rendering
