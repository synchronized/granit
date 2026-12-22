// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/binding.h>
#include <optional>
#include <span>
#include <string_view>

namespace granit::gpu {
/** Slang 源矩阵的物理存储顺序。非矩阵使用 none。 */
enum class matrix_major : std::uint8_t { none, rows, columns };
/** 每个主向量按 stride 字节存储。Portable Uniform 仅接收方形浮点矩阵。 */
struct matrix_layout {
  std::uint32_t dimension{}, stride{};
  matrix_major major{};
  constexpr bool operator==(const matrix_layout&) const = default;
  [[nodiscard]] constexpr bool valid() const noexcept {
    return (dimension == 3 || dimension == 4) && stride == 16 &&
           (major == matrix_major::rows || major == matrix_major::columns);
  }
};
/** 旧归档与未声明类型的手写反射使用 unknown，不能据此推断逻辑类型。 */
enum class scalar_kind : std::uint8_t { float32, int32, uint32, unknown };
/** 缓冲区成员的目标布局。偏移、单元素大小、对齐和步长均以字节计。
 * 单元素步长可为零。数组须指定非零步长。count 为零仅用于计算可写 Storage 的
 * 唯一成员，偏移为零，大小、对齐和步长一致，最小范围至少容纳一个元素。
 */
struct shader_member {
  std::string_view name;
  std::uint32_t group{}, binding{};
  std::uint64_t offset{}, size{}, alignment{1}, stride{}, count{1};
  matrix_layout matrix{};
  scalar_kind scalar{scalar_kind::unknown};
  std::uint32_t lanes{};
  /** 标量及向量以分量数核对大小，矩阵以主向量长度核对。 */
  [[nodiscard]] constexpr bool valid_type() const noexcept {
    if (scalar == scalar_kind::unknown)
      return !lanes;
    return scalar <= scalar_kind::uint32 && lanes && lanes <= 4 &&
           (matrix.dimension ? scalar == scalar_kind::float32 && lanes == matrix.dimension
                             : size == lanes * 4);
  }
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
} // namespace granit::gpu
