// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <cmath>
#include <granit/standard/lighting/lighting.h>
#include <numbers>

namespace granit::rendering {
namespace {
using vec = caors::math::vec3_t<float>;
bool finite(vec v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
}
caors::result<forward_lighting, light_issue> forward_lighting::pack(vec eye,
                                                                    std::span<const light> lights) {
  using enum light_issue;
  if (!finite(eye))
    return caors::unexpected{invalid_eye};
  if (lights.size() > forward_lighting::capacity)
    return caors::unexpected{light_issue::capacity};
  forward_lighting result;
  result.rows_[0] = {eye.x, eye.y, eye.z, static_cast<float>(lights.size())};
  std::size_t i = 1;
  for (auto& l : lights) {
    auto* sun = std::get_if<directional_light>(&l);
    auto* spot = std::get_if<spot_light>(&l);
    auto* bulb = spot ? &spot->source : std::get_if<point_light>(&l);
    auto color = sun ? sun->color : bulb->color;
    auto power = sun ? sun->lux : bulb->candela;
    if (!std::ranges::all_of(color, [](float x) { return x >= 0 && std::isfinite(x); }))
      return caors::unexpected{invalid_color};
    if (!std::isfinite(power) || power < 0)
      return caors::unexpected{invalid_intensity};
    result.rows_[i + 2] = {color[0], color[1], color[2], power};
    if (bulb) {
      auto p = bulb->position;
      if (!finite(p))
        return caors::unexpected{invalid_position};
      if (bulb->range && (!std::isfinite(*bulb->range) || *bulb->range <= 0))
        return caors::unexpected{invalid_range};
      result.rows_[i] = {p.x, p.y, p.z, spot ? 2.f : 1.f};
      result.rows_[i + 1][3] = bulb->range.value_or(0);
    }
    if (sun || spot) {
      auto d = sun ? sun->direction : spot->direction;
      double len = std::hypot(double(d.x), double(d.y), double(d.z));
      if (!std::isfinite(len) || len == 0)
        return caors::unexpected{invalid_direction};
      auto& dir = result.rows_[i + 1];
      dir = {float(d.x / len), float(d.y / len), float(d.z / len), dir[3]};
    }
    if (spot) {
      if (!(spot->inner >= 0 && spot->inner < spot->outer &&
            spot->outer <= std::numbers::pi_v<float> / 2))
        return caors::unexpected{invalid_cone};
      auto inner = std::cos(spot->inner), outer = std::max(0.f, std::cos(spot->outer));
      if (inner <= outer)
        return caors::unexpected{invalid_cone};
      result.rows_[i + 3] = {inner, outer, 0, 0};
    }
    i += 4;
  }
  return result;
}
} // namespace granit::rendering
