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

/** 不可变程序快照。副本共享所属库，可并发只读，查询失败时为空。 */
class shader_program {
public:
  struct stages {
    const shader_artifact* vertex{};
    const shader_artifact* fragment{};
    const shader_artifact* compute{};
  };
  shader_program() noexcept = default;
  [[nodiscard]] explicit operator bool() const noexcept { return bool(data_); }
  /** 仅对非空程序解引用。未参与的阶段为空，返回值借用至最后一份快照释放。 */
  [[nodiscard]] const stages* operator->() const noexcept { return data_.get(); }

private:
  friend class shader_library;
  explicit shader_program(std::shared_ptr<const stages> data) noexcept : data_(std::move(data)) {}
  std::shared_ptr<const stages> data_;
};

/** 当前构建的目标代码格式，无需创建设备。 */
[[nodiscard]] GRANIT_GPU_API shader_format target_shader_format() noexcept;

/** 当前构建目标的不可变 CPU 制品库。副本共享数据，可并发只读。
 * 所有加载入口均校验整批输入，仅保留当前目标的代码和反射。缺少当前目标时加载失败。
 * 跨目标检查使用宿主工具 shader_tools::library_reader。 */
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
  [[nodiscard]] explicit operator bool() const noexcept { return bool(data_); }
  /** 有程序目录的库按完整配对消费，独立阶段库不含目录。 */
  [[nodiscard]] GRANIT_GPU_API bool has_programs() const noexcept;
  /** 按当前构建目标精确查询程序。省略选择只匹配空选择，缺失时返回空程序。 */
  [[nodiscard]] shader_program
  find_program(std::string_view shader, std::string_view program,
               std::span<const std::byte> selection = {}) const noexcept {
    return find_program({shader, program, target_shader_format(), selection});
  }
  /** 精确匹配，不回退到别名或其他格式。返回的程序可独立于库变量持有。 */
  [[nodiscard]] GRANIT_GPU_API shader_program find_program(shader_program_key key) const noexcept;
  /** 只查当前构建目标，不回退到同名的其他格式。借用期同显式查询。 */
  [[nodiscard]] const shader_artifact* find(std::string_view name) const noexcept {
    return find(name, target_shader_format());
  }
  /** 名称缺失或格式与当前目标不符返回空指针。制品和代码借用至最后一份库快照释放。 */
  [[nodiscard]] GRANIT_GPU_API const shader_artifact* find(std::string_view name,
                                                           shader_format format) const noexcept;

private:
  struct storage;
  std::shared_ptr<const storage> data_;
};
} // namespace granit::gpu
