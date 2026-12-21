// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/base/result.h>
#include <granit/gpu/export.h>
#include <granit/gpu/shader/archive.h>
#include <granit/gpu/shader/artifact.h>
#include <granit/gpu/shader/reflection.h>
#include <memory>

namespace granit::gpu {

/** 不可变入口快照，可复制并并发只读。查询结果借用至最后一份快照释放。 */
class shader_reflection {
public:
  /** 深复制所有输入。重复入口、重复绑定或非法成员布局返回 invalid_argument。 */
  [[nodiscard]] static GRANIT_GPU_API caors::result<shader_reflection>
  create(std::span<const reflected_entry> entries) noexcept;
  [[nodiscard]] GRANIT_GPU_API std::span<const reflected_entry> entries() const noexcept;
  /** 精确匹配入口名和阶段，缺失返回空指针。 */
  [[nodiscard]] GRANIT_GPU_API const reflected_entry* find(std::string_view name,
                                                           shader_stage stage) const noexcept;

private:
  struct storage;
  std::shared_ptr<const storage> data_;
};

/** 一份已验证的目标代码及其反射。输入借用到 load 返回。 */
struct shader_artifact {
  std::string_view name;
  shader_code code;
  shader_reflection reflection;
};

/** 逻辑名称和一个由宿主 encode_stage 生成的完整阶段。两者仅借用至加载返回。 */
struct encoded_shader {
  std::string_view name;
  std::span<const std::byte> bytes;
};

/** 借用程序的完整阶段组合。未参与的阶段为空。 */
struct shader_program {
  const shader_artifact* vertex{};
  const shader_artifact* fragment{};
  const shader_artifact* compute{};
};

/** 当前构建的目标代码格式，无需创建设备。 */
[[nodiscard]] GRANIT_GPU_API shader_format target_shader_format() noexcept;

/** 不可变 CPU 制品库。副本共享数据，可并发只读。 */
class shader_library {
public:
  /** 复制名称和代码，保留反射快照。空库、无效结构或重复名称与格式组合整批失败。 */
  [[nodiscard]] static GRANIT_GPU_API caors::result<shader_library>
  load(std::span<const shader_artifact> artifacts) noexcept;
  /** 检查版本、摘要和布局后整批加载，失败不交付部分结果。
   * 仅接受可信工具已验证的制品。摘要检测损坏，不验证来源或重新编译代码。 */
  [[nodiscard]] static GRANIT_GPU_API caors::result<shader_library>
  load_encoded(std::span<const encoded_shader> shaders) noexcept;
  /** 从可信工具生成的完整单文件加载。输入仅借用至返回，失败不发布部分程序。 */
  [[nodiscard]] static GRANIT_GPU_API caors::result<shader_library>
  load_archive(std::span<const std::byte> bytes) noexcept;
  /** 从目录和按序排列的完整载荷加载，不要求连续内存。借用期同 load_archive。 */
  [[nodiscard]] static GRANIT_GPU_API caors::result<shader_library>
  load_parts(const shader_library_parts& parts) noexcept;
  /** 精确匹配，缺失返回空指针。结果借用至最后一份库快照释放。 */
  [[nodiscard]] GRANIT_GPU_API const shader_program*
  find_program(shader_program_key key) const noexcept;
  /** 只查当前构建目标，不回退到同名的其他格式。借用期同显式查询。 */
  [[nodiscard]] const shader_artifact* find(std::string_view name) const noexcept {
    return find(name, target_shader_format());
  }
  /** 缺失返回空指针。制品和代码借用至最后一份库快照释放。 */
  [[nodiscard]] GRANIT_GPU_API const shader_artifact* find(std::string_view name,
                                                           shader_format format) const noexcept;

private:
  struct storage;
  std::shared_ptr<const storage> data_;
};
} // namespace granit::gpu
