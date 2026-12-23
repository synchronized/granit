// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../formats/shader/spirv_sampling.h"
#include "../formats/shader/spirv_storage.h"
#include "../shared/sampling.h"
#include <algorithm>
#include <caors/containers/string.h>
#include <granit/shader_tools/compiler.h>
#include <granit/standard/material/surface_layout.h>
#include <spirv_reflect.h>

namespace granit::shader_tools {
namespace {
struct reflected {
  SpvReflectShaderModule module{};
  ~reflected() { spvReflectDestroyShaderModule(&module); }
};
// SPIRV-Reflect 在递归解析数组元素时丢弃成员装饰。按所属结构和成员编号
// 读取原始 MatrixStride，不能从 ArrayStride 反推，数组元素可能含额外填充。
std::uint32_t member_stride(std::span<const std::uint32_t> words,
                            const SpvReflectTypeDescription* owner, unsigned index) {
  if (!owner)
    return 0;
  for (auto ops = words.subspan(5); !ops.empty();) {
    auto count = ops[0] >> 16;
    if (!count || count > ops.size())
      return 0;
    if (count == 5 && (ops[0] & 0xffffu) == SpvOpMemberDecorate && ops[1] == owner->id &&
        ops[2] == index && ops[3] == SpvDecorationMatrixStride)
      return ops[4];
    ops = ops.subspan(count);
  }
  return 0;
}
bool describe(field_layout& field, const SpvReflectTypeDescription* type, const char* name) {
  if (!type || type->traits.numeric.scalar.width != 32)
    return false;
  if (name)
    field.name = name;
  field.lanes = std::max(1u, type->traits.numeric.vector.component_count);
  if (type->type_flags & SPV_REFLECT_TYPE_FLAG_INT)
    field.scalar =
        type->traits.numeric.scalar.signedness ? scalar_kind::int32 : scalar_kind::uint32;
  else if (!(type->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT))
    return false;
  return field.lanes <= 4 && field.size >= field.element_size() &&
         field.offset % field.alignment() == 0 &&
         (!field.stride ||
          (field.stride >= field.element_size() && field.stride % field.alignment() == 0 &&
           std::uint64_t(field.count) * field.stride <= field.size));
}

// 这里只核对物理布局，业务参数身份必须来自同一份源码定义。
bool equivalent(const resource_layout& a, const resource_layout& b) {
  if (a.group != b.group || a.binding != b.binding || a.kind != b.kind ||
      a.sampling != b.sampling || a.min_size != b.min_size)
    return false;
  if (a.kind == gpu::binding_kind::uniform_buffer && b.fields.size() == 1) {
    auto& packed = b.fields.front();
    // Tint 用 uint4 数组保存原始字节，读取时再 bitcast。只接受完整等长的块。
    if (packed.offset == 0 && packed.lanes == 4 && packed.stride == 16 &&
        packed.scalar == scalar_kind::uint32 && packed.name == "inner" &&
        packed.size == a.min_size && std::uint64_t(packed.count) * 16 == a.min_size)
      return true;
  }
  return std::ranges::equal(a.fields, b.fields, [](const auto& x, const auto& y) {
    return x.offset == y.offset && x.size == y.size && x.count == y.count && x.stride == y.stride &&
           x.scalar == y.scalar && x.lanes == y.lanes && x.matrix == y.matrix;
  });
}
}
caors::result<void, diagnostic> validate_portable_budget(const portable_interface& layout) {
  auto reject = [&](caors::string message) {
    return caors::unexpected{diagnostic{layout.entry, std::move(message)}};
  };
  auto excess = [](std::string_view field, std::uint64_t actual, std::uint64_t limit) {
    return caors::string(field) + " " + caors::string(std::to_string(actual)) +
           " 超过 portable 上限 " + caors::string(std::to_string(limit));
  };
  const bool compute = layout.execution == stage::compute;
  if (compute) {
    auto& size = layout.workgroup;
    constexpr unsigned axes[] = {128, 128, 64};
    constexpr const char* names[] = {"工作组 X", "工作组 Y", "工作组 Z"};
    for (unsigned i = 0; i < 3; ++i) {
      if (!size[i])
        return reject("工作组各轴必须非零");
      if (size[i] > axes[i])
        return reject(excess(names[i], size[i], axes[i]));
    }
    // 先检查各轴，再求积，避免外部传入的超大尺寸溢出。
    const auto invocations = size[0] * size[1] * size[2];
    if (invocations > 128)
      return reject(excess("工作组调用数", invocations, 128));
  } else if (layout.execution != stage::vertex && layout.execution != stage::fragment)
    return reject("未知着色器阶段");

  unsigned uniforms = 0, storage = 0, textures = 0, samplers = 0;
  for (auto& r : layout.resources) {
    auto fail = [&](caors::string message) {
      return caors::unexpected{diagnostic{layout.entry + " [" +
                                              caors::string(std::to_string(r.group)) + "][" +
                                              caors::string(std::to_string(r.binding)) + "]",
                                          std::move(message)}};
    };
    if (!gpu::detail::valid_sampling(r.kind, r.sampling))
      return fail("采样描述与绑定类型不匹配");
    if (r.group >= 4)
      return fail(excess("组号", r.group, 3));
    if (compute && r.group)
      return fail("当前计算管线仅支持第零组");
    switch (r.kind) {
    case gpu::binding_kind::uniform_buffer:
      if (++uniforms > 12)
        return fail(excess("Uniform 数量", uniforms, 12));
      if (r.min_size > 16384)
        return fail(excess("Uniform 字节数", r.min_size, 16384));
      break;
    case gpu::binding_kind::storage_buffer:
    case gpu::binding_kind::read_only_storage:
      if (r.kind == gpu::binding_kind::storage_buffer && !compute)
        return fail("当前图形管线不支持可写 Storage");
      if (++storage > 4)
        return fail(excess("Storage 数量", storage, 4));
      if (r.min_size > 134217728)
        return fail(excess("Storage 字节数", r.min_size, 134217728));
      break;
    case gpu::binding_kind::texture:
      if (compute)
        return fail("当前计算管线不支持采样纹理");
      if (++textures > 16)
        return fail(excess("采样纹理数量", textures, 16));
      break;
    case gpu::binding_kind::sampler:
      if (compute)
        return fail("当前计算管线不支持采样器");
      if (++samplers > 16)
        return fail(excess("采样器数量", samplers, 16));
      break;
    default:
      return fail("未知资源种类");
    }
  }
  return {};
}

caors::result<portable_interface, diagnostic>
reflect_portable(std::span<const std::uint32_t> words) {
  auto fail = [](caors::string message, caors::string where = "SPIR-V") {
    return caors::unexpected{diagnostic{std::move(where), std::move(message)}};
  };
  reflected owner;
  auto& m = owner.module;
  if (words.size() < 5 || spvReflectCreateShaderModule(words.size_bytes(), words.data(), &m) !=
                              SPV_REFLECT_RESULT_SUCCESS)
    return fail("无效模块");
  if (m.entry_point_count != 1 || m.push_constant_block_count)
    return fail("可移植制品需要单入口且不支持推送常量");
  granit::detail::spirv_sampling sampling;
  if (!sampling.inspect(m))
    return fail("无法追溯采样绑定或同一绑定混用比较采样");
  auto& e = m.entry_points[0];
  portable_interface out{};
  out.entry = e.name;
  switch (e.shader_stage) {
  case SPV_REFLECT_SHADER_STAGE_VERTEX_BIT:
    out.execution = stage::vertex;
    break;
  case SPV_REFLECT_SHADER_STAGE_FRAGMENT_BIT:
    out.execution = stage::fragment;
    break;
  case SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT:
    out.execution = stage::compute;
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
      auto location = out.entry + " [" + caors::string(std::to_string(b.set)) + "][" +
                      caors::string(std::to_string(b.binding)) + "]";
      if (b.count != 1 || b.array.dims_count)
        return fail("仅支持单资源绑定", location);
      resource_layout item{b.set, b.binding, gpu::binding_kind::uniform_buffer, {}};
      if (b.name)
        item.name = b.name;
      switch (b.descriptor_type) {
      case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
        if (!sampling.describe(b, item.sampling))
          return fail("采样器类别无效", location);
        item.kind = gpu::binding_kind::sampler;
        break;
      case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
        if (!sampling.describe(b, item.sampling))
          return fail("不支持该纹理维度或采样类型", location);
        item.kind = gpu::binding_kind::texture;
        break;
      case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
        // std140 末尾可能有填充。Web 端按整块读取，绑定须覆盖完整块。
        item.min_size = b.block.padded_size;
        for (unsigned k = 0; k < b.block.member_count; ++k) {
          auto& member = b.block.members[k];
          // Slang 的 std140 数组可能包在等大小的单字段结构中，只解开这一层。
          bool wrapped = member.member_count == 1 && !member.array.dims_count &&
                         member.members[0].array.dims_count == 1 && member.members[0].offset == 0 &&
                         member.members[0].size == member.size;
          auto& f = wrapped ? member.members[0] : member;
          if (f.member_count || !f.size || f.array.dims_count > 1)
            return fail("仅支持平铺标量、向量、方阵和一维定长数组", location);
          auto count = f.array.dims_count ? f.array.dims[0] : 1u;
          if (!count || (f.array.dims_count && !f.array.stride))
            return fail("数组布局不确定", location);
          item.fields.push_back({member.offset, f.size, count, f.array.stride});
          auto& field = item.fields.back();
          auto& matrix = f.numeric.matrix;
          if (matrix.column_count) {
            bool row = f.decoration_flags & SPV_REFLECT_DECORATION_ROW_MAJOR;
            bool col = f.decoration_flags & SPV_REFLECT_DECORATION_COLUMN_MAJOR;
            // Slang 将源矩阵转置为 SPIR-V 类型，源行对应 SPIR-V 的列。
            auto stride = matrix.stride;
            if (!stride && f.array.dims_count)
              stride =
                  member_stride(words, wrapped ? member.type_description : b.block.type_description,
                                wrapped ? 0 : k);
            field.matrix = {matrix.column_count, stride,
                            row ? gpu::matrix_major::columns : gpu::matrix_major::rows};
            if (row == col || matrix.row_count != matrix.column_count || !field.matrix.valid() ||
                !f.type_description ||
                !(f.type_description->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT) ||
                f.size !=
                    std::uint64_t(count) * (field.stride ? field.stride : field.element_size()))
              return fail("矩阵维度、主序或 MatrixStride 不符合 Portable 布局", location);
          }
          if (!describe(item.fields.back(), f.type_description, member.name) ||
              member.offset > UINT32_MAX - f.size)
            return fail("不支持该 Uniform 字段的类型或布局", location);
          item.min_size = std::max(item.min_size, member.offset + f.size);
        }
        break;
      case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER: {
        bool readonly = (b.decoration_flags & SPV_REFLECT_DECORATION_NON_WRITABLE) != 0 ||
                        b.resource_type == SPV_REFLECT_RESOURCE_FLAG_SRV;
        if (out.execution == stage::vertex && readonly) {
          item.kind = gpu::binding_kind::read_only_storage;
          item.min_size = granit::detail::object_stride(b);
          if (!item.min_size)
            return fail("顶点只读对象表需要紧排 float4 记录", location);
          break;
        }
        auto stride = granit::detail::runtime_storage_stride(b);
        if (out.execution != stage::compute || !stride)
          return fail("仅支持计算可写 Storage 的紧排标量、二或四分量向量运行时数组", location);
        item.kind = gpu::binding_kind::storage_buffer;
        item.fields.push_back({0, stride, 0, stride});
        if (!describe(item.fields.back(), b.block.members[0].type_description, b.name))
          return fail("不支持该 Storage 元素", location);
        item.min_size = stride;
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

caors::result<portable_interface, diagnostic>
reflect_portable_pair(std::span<const std::uint32_t> native, std::span<const std::uint32_t> web) {
  auto a = reflect_portable(native);
  if (a.failed())
    return a;
  auto b = reflect_portable(web);
  if (b.failed())
    return b;
  auto& x = a.value();
  auto& y = b.value();
  if (x.entry != y.entry || x.execution != y.execution ||
      !std::ranges::equal(x.workgroup, y.workgroup) || x.resources.size() != y.resources.size())
    return caors::unexpected{diagnostic{x.entry, "双目标入口、阶段、工作组或绑定数量不一致"}};
  for (std::size_t i = 0; i < x.resources.size(); ++i) {
    auto& item = x.resources[i];
    auto location = x.entry + " [" + caors::string(std::to_string(item.group)) + "][" +
                    caors::string(std::to_string(item.binding)) + "]";
    if (!equivalent(item, y.resources[i]))
      return caors::unexpected{diagnostic{location, "双目标资源类型或字段布局不一致"}};
    for (std::size_t j = 0; j < item.fields.size(); ++j) {
      auto& f = item.fields[j];
      auto prior = std::span(item.fields).first(j);
      if (f.name.empty() || std::ranges::find(prior, f.name, &field_layout::name) != prior.end())
        return caors::unexpected{diagnostic{location, "原生制品缺少字段名称或名称重复"}};
    }
  }
  return a;
}
namespace {
auto with_fragment(const portable_interface& layout, auto resolve) {
  caors::vector<gpu::shader_binding> bindings;
  caors::vector<gpu::shader_member> fields;
  for (auto& r : layout.resources) {
    bindings.push_back({r.group, r.binding, r.kind, layout.execution, r.min_size, r.sampling});
    for (auto& f : r.fields)
      fields.push_back({f.name, r.group, r.binding, f.offset, f.element_size(), f.alignment(),
                        f.stride, f.count, f.matrix, f.scalar, f.lanes});
  }
  return resolve(gpu::reflected_entry{layout.entry, layout.execution, bindings, fields});
}
}
caors::result<rendering::material_layout, rendering::layout_error>
resolve_material_layout(gpu::shader_format target, const portable_interface& layout,
                        rendering::material_layout_desc desc) {
  return with_fragment(layout, [&](const auto& entry) {
    return rendering::material_layout::resolve(target, entry, desc);
  });
}
caors::result<rendering::material_layout, rendering::layout_error>
resolve_standard_surface(gpu::shader_format target, const portable_interface& layout) {
  for (const auto& resource : layout.resources)
    for (const auto& field : resource.fields)
      if (resource.binding == 0 && field.size != field.element_size())
        return caors::unexpected{rendering::layout_error{rendering::material_issue::incompatible,
                                                         target,
                                                         resource.group,
                                                         resource.binding,
                                                         {},
                                                         field.name}};
  return with_fragment(layout, [&](const auto& entry) {
    return rendering::standard_surface_layout::resolve(target, entry);
  });
}
} // namespace granit::shader_tools
