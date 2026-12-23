// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/gpu/shader/archive.h>
#include <granit/shader_tools/artifact.h>
#include <memory>
#include <optional>

namespace granit::shader_tools {
/** 借用未修改的成功编译结果。可按阶段提供标准库查询别名，空名称不建立别名。 */
struct library_input {
  std::string_view shader;
  const program_artifact& artifact;
  std::string_view vertex{}, fragment{}, compute{};
};
/** 自持有的逻辑目录与去重阶段，载荷序号只在本库内有效。 */
struct library_archive {
  caors::vector<std::byte> directory;
  caors::vector<caors::vector<std::byte>> payloads;
  /** 用调用方的暂存数组构造借用视图。使用期间不得修改、移动或销毁数组和归档。 */
  [[nodiscard]] gpu::shader_library_parts
  view(caors::vector<std::span<const std::byte>>& storage) const& {
    storage.clear();
    storage.reserve(payloads.size());
    for (const auto& payload : payloads)
      storage.emplace_back(payload);
    return {directory, storage};
  }
  gpu::shader_library_parts view(caors::vector<std::span<const std::byte>>&) const&& = delete;
};
/** 返回程序的规范选择字节，独立于目标及构建指纹，可用于精确查询。 */
[[nodiscard]] caors::result<caors::vector<std::byte>, diagnostic>
selection_key(const program_artifact& program);
/** 每个程序必须完整提供所有请求目标。失败不交付部分目录。 */
[[nodiscard]] caors::result<library_archive, diagnostic>
build_library(std::span<const library_input> inputs, std::span<const gpu::shader_format> targets);
/** 将已构建的归档编码为单个 .grshlib 文件。 */
[[nodiscard]] caors::result<caors::vector<std::byte>, diagnostic>
encode_library(const library_archive& archive);
/** 已校验目录中的阶段引用，摘要覆盖完整 GRSH。 */
struct library_stage_info {
  stage execution;
  caors::string alias, entry;
  std::uint32_t payload;
  caors::sha256_digest digest;
};
/** 可用于精确查询的程序信息，包含各阶段的实际入口和别名。 */
struct library_program_info {
  caors::string shader, program;
  gpu::shader_format format;
  caors::vector<std::byte> selection;
  caors::vector<library_stage_info> stages;
};
/** 检查目录、引用与摘要，返回自持有的索引。设备代码合法性仍由运行时检查。 */
[[nodiscard]] caors::result<caors::vector<library_program_info>, diagnostic>
inspect_library(std::span<const std::byte> file);

/** 离线阶段视图。artifact 为完整 GRSH，code 为其中的小端字节或文本，不保证对齐。 */
struct library_stage_view {
  std::span<const std::byte> artifact, code;
  gpu::reflected_entry reflection;
};

/** 自持有的只读归档。副本共享存储，支持并发查询，无需设备或编译会话。 */
class library_reader {
  struct storage;
  std::shared_ptr<const storage> data_;

public:
  /** 复制文件，检查整个目录、摘要及每个唯一阶段的反射。目标代码不做设备验证。 */
  [[nodiscard]] static caors::result<library_reader, diagnostic>
  load(std::span<const std::byte> file);
  /** 按完整选择键和阶段精确查找，未命中返回空。视图借用至最后一份持有者释放。 */
  [[nodiscard]] std::optional<library_stage_view> find(gpu::shader_program_key key,
                                                       stage execution) const& noexcept;
  std::optional<library_stage_view> find(gpu::shader_program_key, stage) const&& = delete;
};
} // namespace granit::shader_tools
