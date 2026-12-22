// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../shared/vector_checks.h"
#include <algorithm>
#include <caors/containers/vector.h>
#include <cmath>
#include <granit/standard/debug/debug_draw.h>

namespace granit::rendering {
namespace {
using enum debug_issue;
bool valid(const debug_point& v) {
  return std::isfinite(v.position[0]) && std::isfinite(v.position[1]) && v.color[3] <= 1 &&
         detail::finite_components(v.color, 0.f);
}
bool valid(const screen_line& l) {
  return valid(l.from) && valid(l.to) && std::isfinite(l.width) && l.width > 0;
}
bool valid(const screen_triangle& t) { return valid(t.a) && valid(t.b) && valid(t.c); }
}
debug_result<void> debug_list::append(std::span<const screen_primitive> commands) {
  if (commands.size() > capacity_ - size())
    return caors::unexpected{capacity};
  for (auto& cmd : commands)
    if (!std::visit([](auto& item) { return valid(item); }, cmd))
      return caors::unexpected{invalid_parameter};
  screen_.insert(screen_.end(), commands.begin(), commands.end());
  return {};
}
debug_result<void> debug_list::append_screen_to(canvas_list& list,
                                                std::optional<canvas_rect> clip) const {
  caors::vector<canvas_vertex> vertices;
  caors::vector<std::uint32_t> indices;
  for (auto& cmd : screen_) {
    auto base = static_cast<std::uint32_t>(vertices.size());
    if (auto* t = std::get_if<screen_triangle>(&cmd)) {
      if (base > UINT32_MAX - 3 || indices.size() > UINT32_MAX - 3)
        return caors::unexpected{capacity};
      for (auto& v : {t->a, t->b, t->c})
        vertices.push_back({v.position, {}, v.color});
      indices.insert(indices.end(), {base, base + 1, base + 2});
      continue;
    }
    const auto& line = std::get<screen_line>(cmd);
    auto a = line.from.position, b = line.to.position;
    double dx = double(b[0]) - a[0], dy = double(b[1]) - a[1];
    auto length = std::hypot(dx, dy);
    if (!length)
      continue;
    if (base > UINT32_MAX - 4 || indices.size() > UINT32_MAX - 6)
      return caors::unexpected{capacity};
    auto scale = line.width / (2 * length);
    float nx = static_cast<float>(-dy * scale), ny = static_cast<float>(dx * scale);
    vertices.push_back({{a[0] + nx, a[1] + ny}, {}, line.from.color});
    vertices.push_back({{a[0] - nx, a[1] - ny}, {}, line.from.color});
    vertices.push_back({{b[0] - nx, b[1] - ny}, {}, line.to.color});
    vertices.push_back({{b[0] + nx, b[1] + ny}, {}, line.to.color});
    indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
  }
  if (!vertices.empty() && list.append(vertices, indices, {{}, {}, clip}).failed())
    return caors::unexpected{invalid_parameter};
  return {};
}
} // namespace granit::rendering
