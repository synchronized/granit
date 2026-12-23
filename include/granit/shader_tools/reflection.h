// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/gpu/shader/reflection.h>
#include <granit/rendering/material_layout.h>
#include <granit/shader_tools/source.h>

namespace granit::shader_tools {
/** 物理字段类型。逻辑参数身份和类型转换由材质定义决定。 */
using gpu::scalar_kind;
/** size 为整个字段的字节数。count 为零表示计算 Storage 运行时数组，此时 size 为步长。 */
struct field_layout {
  std::uint32_t offset, size, count, stride;
  caors::string name{};
  scalar_kind scalar{};
  std::uint32_t lanes{1};
  gpu::matrix_layout matrix{};
  [[nodiscard]] std::uint32_t element_size() const noexcept {
    return matrix.dimension ? matrix.dimension * matrix.stride : lanes * 4;
  }
  [[nodiscard]] std::uint32_t alignment() const noexcept {
    return (count && stride) || lanes >= 3 ? 16u : element_size();
  }
  bool operator==(const field_layout&) const = default;
};
/** min_size 为最小绑定字节数。顶点只读对象表用一个记录的步长，fields 留空。 */
struct resource_layout {
  std::uint32_t group, binding;
  gpu::binding_kind kind;
  caors::vector<field_layout> fields;
  caors::string name{};
  std::uint32_t min_size{};
  gpu::sampling_layout sampling{};
  bool operator==(const resource_layout&) const = default;
};
struct portable_interface {
  caors::string entry;
  stage execution = stage::vertex;
  std::uint32_t workgroup[3]{};
  caors::vector<resource_layout> resources;
  bool operator==(const portable_interface&) const = default;
};
/** 按 portable 配置核对单阶段反射的组号、资源数量、最小范围和工作组大小。
 * 输入仅在调用期间借用。可并发调用。完整 Program 编译会自动执行此检查。 */
[[nodiscard]] caors::result<void, diagnostic>
validate_portable_budget(const portable_interface& layout);

/** 从已验证的单入口 SPIR-V 读取物理绑定与字节布局。仅覆盖首版可移植子集。
 * 返回各自的物理类型与名称。跨目标比较使用 reflect_portable_pair。失败附带位置。
 */
[[nodiscard]] caors::result<portable_interface, diagnostic>
reflect_portable(std::span<const std::uint32_t> words);

/** 核对已验证的 Slang SPIR-V 与同入口 WGSL 回译得到的 SPIR-V。
 * 成功返回自持有的原生字段名、物理类型和两端通用的绑定布局。失败不返回部分接口。
 * 调用方负责保证回译输入来自实际交付的 WGSL。此函数不检查顶点输入输出位置。
 */
[[nodiscard]] caors::result<portable_interface, diagnostic>
reflect_portable_pair(std::span<const std::uint32_t> native, std::span<const std::uint32_t> web);
/** 将实际交付的目标接口映射为 CPU 布局。双目标配对时传入 paired_layout。 */
[[nodiscard]] caors::result<rendering::material_layout, rendering::layout_error>
resolve_material_layout(gpu::shader_format target, const portable_interface& layout,
                        rendering::material_layout_desc desc);
/** 严格解析标准表面片元，额外检查固定的字段偏移。双目标传入 paired_layout。 */
[[nodiscard]] caors::result<rendering::material_layout, rendering::layout_error>
resolve_standard_surface(gpu::shader_format target, const portable_interface& layout);
} // namespace granit::shader_tools
