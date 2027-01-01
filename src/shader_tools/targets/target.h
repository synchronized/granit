// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../formats/shader/binary.h"
#include "../artifact.h"
#include "../input_hash.h"
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/shader_tools/artifact.h>
#include <slang.h>

namespace granit::shader_tools::detail {
using gpu::shader_format;
using granit::detail::shader_codec::writer;
using words_view = std::span<const std::uint32_t>;

// 两个目标最终都使用已验证的 SPIR-V 进行物理反射。回译存储由调用方保活。
struct validation_input {
  const validation_tools& tools;
  const std::filesystem::path& directory;
  std::size_t index;
  const caors::string& where;
  input_hash& hash;
  validation_cache* cache;
  caors::vector<std::uint32_t> converted{};
};

struct compiler_target {
  shader_format format;
  const char* name;
  SlangCompileTarget slang_format;
  const char* profile;
  bool (*extract)(ISlangBlob&, entry_artifact::payload&);
  build_result<words_view> (*validate)(gpu::shader_code, validation_input&);
  bool (*encode)(gpu::shader_code, writer&);
};

extern const compiler_target spirv_target;
extern const compiler_target wgsl_target;
// 槽位只由此表顺序决定，独立于公共枚举和文件编号。
inline constexpr std::array targets{&spirv_target, &wgsl_target};
const compiler_target* find_target(shader_format format) noexcept;
SlangInt target_slot(const compiler_target& target) noexcept;

bool run(caors::vector<std::filesystem::path> args);
bool write(const std::filesystem::path& path, std::span<const std::byte> data);
build_result<portable_interface> optimize_spirv(entry_artifact::payload&, const validation_tools&,
                                                const std::filesystem::path&, const caors::string&);
bool validate_spirv_file(const validation_tools& tools, const std::filesystem::path& path);
inline auto validation_failure(const validation_input& in, caors::string message) {
  return caors::unexpected{build_error{step::validate, {in.where, std::move(message)}, {}}};
}
} // namespace granit::shader_tools::detail
