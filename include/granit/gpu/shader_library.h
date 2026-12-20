// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/device.h>
#include <memory>

namespace granit::gpu {

/** 缓冲区成员的目标布局。偏移、单元素大小、对齐和步长均以字节计。
 * 单元素步长可为零。数组须指定非零步长。count 为零仅用于计算可写 Storage 的
 * 唯一成员，偏移为零，大小、对齐和步长一致，最小范围至少容纳一个元素。
 */
struct shader_member {
  std::string_view name;
  std::uint32_t group{}, binding{};
  std::uint64_t offset{}, size{}, alignment{1}, stride{}, count{1};
};

/** 该入口使用的有符号 32 位特化项。编号仅对当前目标和阶段有效。 */
struct reflected_constant {
  std::string_view name;
  std::uint32_t id{};
  std::int32_t default_value{};
};

/** 单阶段入口。绑定与成员仅描述接口，不声明实际资源访问。 */
struct reflected_entry {
  std::string_view name;
  shader_stage stage{};
  std::span<const shader_binding> bindings{};
  std::span<const shader_member> members{};
  std::span<const reflected_constant> constants{};
  /** 按声明名将值映射为目标管线输入。名称缺失返回空，业务取值范围由调用方检查。 */
  [[nodiscard]] std::optional<pipeline_constant> specialize(std::string_view parameter,
                                                            std::int32_t value) const noexcept {
    for (auto& c : constants)
      if (c.name == parameter)
        return pipeline_constant{c.id, value};
    return std::nullopt;
  }
};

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
  /** 缺失返回空指针。制品和代码借用至最后一份库快照释放。 */
  [[nodiscard]] GRANIT_GPU_API const shader_artifact* find(std::string_view name,
                                                           shader_format format) const noexcept;

private:
  struct storage;
  std::shared_ptr<const storage> data_;
};
} // namespace granit::gpu
