// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <granit/rendering/material_layout.h>
namespace granit_tests {
inline auto matrix_parameters(bool update) {
  caors::mat3 basis{0.f}, bone{0.f};
  caors::mat4 transform{0.f}, frame{0.f};
  basis[2][1] = 2;
  transform[1][2] = 3;
  bone[2][0] = 4;
  frame[3][1] = 5;
  return std::array<granit::rendering::parameter_desc, 5>{
      {{caors::guid::from_bytes({7}), update ? "renamed" : "color", "tint",
        caors::vec4{0, 1, 0, 1}},
       {caors::guid::from_bytes({8}), "basis", "basis", basis},
       {caors::guid::from_bytes({9}), "transform", "transform", transform},
       {caors::guid::from_bytes({10}), "bones", "bones", caors::vector<caors::mat3>{basis, bone}},
       {caors::guid::from_bytes({11}), "frames", "frames",
        caors::vector<caors::mat4>{transform, frame}}}};
}
}
