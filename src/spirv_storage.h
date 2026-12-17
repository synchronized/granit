// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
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
} // namespace granit::detail
