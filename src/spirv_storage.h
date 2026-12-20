// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdint>
#include <spirv_reflect.h>

namespace granit::detail {
// SPIRV-Reflect 将运行时数组步长保存在类型上，块成员的静态大小为零。
inline unsigned runtime_storage_stride(const SpvReflectDescriptorBinding& b) {
  if (b.descriptor_type != SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
      b.block.member_count != 1 || (b.decoration_flags & SPV_REFLECT_DECORATION_NON_WRITABLE) ||
      b.resource_type == SPV_REFLECT_RESOURCE_FLAG_SRV)
    return 0;
  auto& f = b.block.members[0];
  auto* t = f.type_description;
  if (f.offset || f.member_count || !t || t->op != SpvOpTypeRuntimeArray ||
      t->traits.array.dims_count != 1 || t->traits.array.dims[0])
    return 0;
  auto& n = t->traits.numeric;
  auto lanes = n.vector.component_count ? n.vector.component_count : 1u;
  if (n.scalar.width != 32 || n.matrix.column_count || (lanes != 1 && lanes != 2 && lanes != 4))
    return 0;
  return t->traits.array.stride == lanes * 4 ? lanes * 4 : 0;
}

// 顶点对象表仅接受紧排的四分量浮点字段。布局至少容纳一条记录，批次负责索引范围。
inline unsigned object_stride(const SpvReflectDescriptorBinding& binding) {
  if (binding.block.member_count != 1)
    return 0;
  const auto& array = binding.block.members[0];
  const auto* type = array.type_description;
  if (array.offset || !array.member_count || !type || type->op != SpvOpTypeRuntimeArray ||
      type->traits.array.dims_count != 1 || type->traits.array.dims[0] ||
      type->traits.array.stride != std::uint64_t(array.member_count) * 16)
    return 0;
  for (unsigned i = 0; i < array.member_count; ++i) {
    const auto& field = array.members[i];
    if (field.offset != i * 16 || field.size != 16 || !field.type_description ||
        field.type_description->op != SpvOpTypeVector ||
        !(field.type_description->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT) ||
        field.numeric.scalar.width != 32 || field.numeric.vector.component_count != 4)
      return 0;
  }
  return type->traits.array.stride;
}
} // namespace granit::detail
