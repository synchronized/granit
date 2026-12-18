// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../spirv_storage.h"
#include <algorithm>
#include <granit/shader_tools/compiler.h>
#include <spirv_reflect.h>

namespace granit::shader_tools {
namespace {
struct reflected {
  SpvReflectShaderModule module{};
  ~reflected() { spvReflectDestroyShaderModule(&module); }
};
}
caors::result<portable_interface, diagnostic>
reflect_portable(std::span<const std::uint32_t> words) {
  auto fail = [](std::string message, std::string where = "SPIR-V") {
    return caors::unexpected{diagnostic{std::move(where), std::move(message)}};
  };
  reflected owner;
  auto& m = owner.module;
  if (words.size() < 5 || spvReflectCreateShaderModule(words.size_bytes(), words.data(), &m) !=
                              SPV_REFLECT_RESULT_SUCCESS)
    return fail("无效模块");
  if (m.entry_point_count != 1 || m.push_constant_block_count)
    return fail("可移植制品需要单入口且不支持推送常量");
  auto& e = m.entry_points[0];
  portable_interface out{};
  out.entry = e.name;
  switch (e.shader_stage) {
  case SPV_REFLECT_SHADER_STAGE_VERTEX_BIT:
    out.target = stage::vertex;
    break;
  case SPV_REFLECT_SHADER_STAGE_FRAGMENT_BIT:
    out.target = stage::fragment;
    break;
  case SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT:
    out.target = stage::compute;
    out.workgroup[0] = e.local_size.x;
    out.workgroup[1] = e.local_size.y;
    out.workgroup[2] = e.local_size.z;
    break;
  default:
    return fail("不支持该阶段", out.entry);
  }
  for (unsigned i = 0; i < e.descriptor_set_count; ++i) {
    auto& set = e.descriptor_sets[i];
    for (unsigned j = 0; j < set.binding_count; ++j) {
      auto& b = *set.bindings[j];
      auto location =
          out.entry + " [" + std::to_string(b.set) + "][" + std::to_string(b.binding) + "]";
      if (b.count != 1 || b.array.dims_count)
        return fail("仅支持单资源绑定", location);
      resource_layout item{b.set, b.binding, resource_kind::uniform, {}};
      switch (b.descriptor_type) {
      case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
        item.kind = resource_kind::sampler;
        break;
      case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
        if (b.image.dim != SpvDim2D || b.image.arrayed || b.image.ms || b.image.depth == 1)
          return fail("仅支持非深度单采样二维纹理", location);
        item.kind = resource_kind::texture_2d;
        break;
      case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
        for (unsigned k = 0; k < b.block.member_count; ++k) {
          auto& member = b.block.members[k];
          // Slang 的 std140 数组可能包在等大小的单字段结构中，只解开这一层。
          bool wrapped = member.member_count == 1 && !member.array.dims_count &&
                         member.members[0].array.dims_count == 1 && member.members[0].offset == 0 &&
                         member.members[0].size == member.size;
          auto& f = wrapped ? member.members[0] : member;
          if (f.member_count || !f.size || f.array.dims_count > 1 || f.numeric.matrix.column_count)
            return fail("仅支持平铺标量、向量和一维定长数组", location);
          auto count = f.array.dims_count ? f.array.dims[0] : 1u;
          if (!count || (f.array.dims_count && !f.array.stride))
            return fail("数组布局不确定", location);
          item.fields.push_back({member.offset, f.size, count, f.array.stride});
        }
        break;
      case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER: {
        auto stride = granit::detail::runtime_storage_stride(b);
        if (out.target != stage::compute || !stride)
          return fail("仅支持计算可写 Storage 的紧排标量、二或四分量向量运行时数组", location);
        item.kind = resource_kind::storage;
        item.fields.push_back({0, stride, 0, stride});
        break;
      }
      default:
        return fail("不支持的绑定种类", location);
      }
      out.resources.push_back(std::move(item));
    }
  }
  std::ranges::sort(out.resources, {}, [](const auto& resource) {
    return std::pair{resource.group, resource.binding};
  });
  return out;
}
} // namespace granit::shader_tools
