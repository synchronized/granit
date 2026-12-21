// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <string>

namespace granit::shader_tools {
/** 宿主生成代码的目标格式。 */
enum class target { spirv, wgsl };
struct target_profile {
  target format;
  std::string profile;
  bool operator==(const target_profile&) const = default;
};
} // namespace granit::shader_tools
