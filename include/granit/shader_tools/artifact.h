// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/shader_tools/reflection.h>
#include <granit/shader_tools/variant.h>
#include <variant>

namespace granit::shader_tools {
/** 单阶段实际入口、代码和该目标的物理反射。 */
struct entry_artifact {
  entry_ref source;
  std::string emitted_name;
  std::variant<std::vector<std::uint32_t>, std::string> code;
  portable_interface layout;
};
/** 已验证目标，摘要覆盖格式、配置、阶段和实际代码。 */
struct target_artifact {
  target_profile profile;
  std::vector<entry_artifact> entries;
  caors::sha256_digest digest;
};
/** 所有请求目标共同成功后返回。代码、布局及实际读取的源码均由结果持有。 */
struct program_artifact {
  variant_key key;
  std::vector<target_artifact> targets;
  std::vector<dependency> dependencies;
  caors::sha256_digest fingerprint;
};
} // namespace granit::shader_tools
