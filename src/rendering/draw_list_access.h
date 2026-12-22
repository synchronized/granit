// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <granit/rendering/draw.h>

namespace granit::rendering::detail {
// 标准效果只能重排或裁剪自有的列表副本。
struct draw_list_access {
  static caors::vector<draw_packet>& packets(draw_list& list) { return list.packets_; }
};
} // namespace granit::rendering::detail
