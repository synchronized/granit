// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/string.h>
#include <granit/gpu/shader/format.h>
#include <string>

namespace granit::shader_tools {
/** 宿主请求的制品格式和能力配置。 */
struct target_profile {
  gpu::shader_format format{};
  caors::string profile;
  bool operator==(const target_profile&) const = default;
};
} // namespace granit::shader_tools
