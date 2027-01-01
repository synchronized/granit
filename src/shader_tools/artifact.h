// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/map.h>
#include <caors/containers/set.h>
#include <functional>
#include <granit/shader_tools/artifact.h>

namespace granit::shader_tools::detail {
// 仅供标准库命令的一次构建使用，同一会话内工具和目标环境固定。
// 键为完整的实际输出，命中也必须继续核对每个程序的反射、绑定和阶段接口。
struct validation_cache {
  build_session& session;
  caors::set<caors::vector<std::uint32_t>> spirv{};
  caors::map<caors::string, caors::vector<std::uint32_t>, std::less<>> wgsl{};
  build_result<program_artifact> compile(const program_plan& plan) {
    return session.compile_impl(plan, this);
  }
};
struct artifact_validator {
  static build_result<void> validate(program_artifact& artifact, const validation_tools& tools,
                                     const caors::sha256_digest& plan, bool witness,
                                     validation_cache* cache);
};
}
