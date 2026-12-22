// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/unordered_map.h>
#include <granit/gpu/shader/binding.h>
#include <span>
#include <spirv_reflect.h>

namespace granit::detail {
// Tint 回译可能丢失 Depth 标志。沿采样指令的两个操作数追溯到实际绑定。
// 只接受能解析的直接资源，拒绝混用普通和比较采样的同一槽。
class spirv_sampling {
  struct pair {
    unsigned image, sampler;
  };
  caors::unordered_map<unsigned, unsigned> usage_;

public:
  bool inspect(const SpvReflectShaderModule& module) {
    if (!module.descriptor_binding_count)
      return true;
    caors::unordered_map<unsigned, unsigned> loads;
    for (unsigned i = 0; i < module.descriptor_binding_count; ++i) {
      auto& b = module.descriptor_bindings[i];
      if (b.descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
          b.descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER)
        loads.emplace(b.spirv_id, b.spirv_id);
    }
    if (loads.empty())
      return true;
    caors::unordered_map<unsigned, pair> pairs;
    std::span words(spvReflectGetCode(&module), spvReflectGetCodeSize(&module) / sizeof(unsigned));
    if (words.size() < 5)
      return false;
    for (auto ops = words.subspan(5); !ops.empty();) {
      const auto count = ops[0] >> 16;
      if (!count || count > ops.size())
        return false;
      const auto op = ops[0] & 0xffffu;
      if ((op == SpvOpLoad || op == SpvOpCopyObject) && count >= 4) {
        auto it = loads.find(ops[3]);
        if (it != loads.end())
          loads.emplace(ops[2], it->second);
      } else if (op == SpvOpSampledImage && count == 5) {
        auto t = loads.find(ops[3]);
        auto s = loads.find(ops[4]);
        if (t == loads.end() || s == loads.end())
          return false;
        pairs.emplace(ops[2], pair{t->second, s->second});
      } else if ((op >= SpvOpImageSampleImplicitLod && op <= SpvOpImageSampleProjDrefExplicitLod) ||
                 op == SpvOpImageGather || op == SpvOpImageDrefGather) {
        if (count < 5)
          return false;
        auto it = pairs.find(ops[3]);
        if (it == pairs.end())
          return false;
        const bool comparison =
            op == SpvOpImageSampleDrefImplicitLod || op == SpvOpImageSampleDrefExplicitLod ||
            op == SpvOpImageSampleProjDrefImplicitLod ||
            op == SpvOpImageSampleProjDrefExplicitLod || op == SpvOpImageDrefGather;
        for (auto id : {it->second.image, it->second.sampler}) {
          auto& used = usage_[id];
          used |= comparison ? 2u : 1u;
          if (used == 3)
            return false;
        }
      }
      ops = ops.subspan(count);
    }
    return true;
  }

  bool describe(const SpvReflectDescriptorBinding& b, gpu::sampling_layout& out) const {
    auto found = usage_.find(b.spirv_id);
    bool compare = found != usage_.end() && found->second == 2;
    if (b.descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER) {
      if (compare)
        out.sampler = gpu::sampler_kind::comparison;
      return true;
    }
    if (b.image.ms || (b.image.depth == 1 && !compare))
      return false;
    if (b.image.dim == SpvDimCube && !b.image.arrayed)
      out.dimension = gpu::view_dimension::cube;
    else if (b.image.dim == SpvDim2D)
      out.dimension = b.image.arrayed ? gpu::view_dimension::d2_array : gpu::view_dimension::d2;
    else
      return false;
    if (compare)
      out.sample_type = gpu::texture_sample_type::depth;
    return !compare || out.dimension == gpu::view_dimension::d2;
  }
};
} // namespace granit::detail
