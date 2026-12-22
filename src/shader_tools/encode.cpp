// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../formats/shader/codec.h"
#include "../shared/sampling.h"
#include "targets/target.h"
#include <algorithm>
#include <caors/containers/vector.h>
#include <granit/shader_tools/artifact.h>

namespace granit::shader_tools {
namespace {
namespace wire = granit::detail::shader_codec;
}

caors::result<caors::vector<std::byte>, diagnostic> encode_stage(const entry_artifact& entry) {
  auto fail = [&] {
    return caors::unexpected{diagnostic{entry.emitted_name, "无效的运行时阶段制品"}};
  };
  const auto& layout = entry.paired_layout ? *entry.paired_layout : entry.layout;
  auto code = entry.code_view();
  auto* target = detail::find_target(code.format());
  if (layout.entry != entry.emitted_name || layout.execution != entry.source.execution ||
      entry.layout.entry != layout.entry || entry.layout.execution != layout.execution ||
      layout.resources.size() > UINT32_MAX || !target ||
      (target != &detail::wgsl_target && entry.paired_layout))
    return fail();
  wire::writer out;
  out.u32(wire::magic);
  // 只有带字段的阶段需要编码标量类型和分量数。
  bool typed =
      std::ranges::any_of(layout.resources, [](const auto& r) { return !r.fields.empty(); });
  bool sampling = std::ranges::any_of(
      layout.resources, [](const auto& r) { return r.sampling != gpu::sampling_layout{}; });
  out.u32(typed ? wire::typed_version : sampling ? wire::sampling_version : wire::version);
  auto format = wire::formats.encode(code.format());
  auto execution = wire::stages.encode(layout.execution);
  if (!format || !execution)
    return fail();
  out.u32(format);
  out.u32(execution);
  if (!out.required_text(layout.entry))
    return fail();
  out.u32(static_cast<std::uint32_t>(layout.resources.size()));
  for (const auto& r : layout.resources) {
    if (r.group >= 4 || r.fields.size() > UINT32_MAX)
      return fail();
    out.u32(r.group);
    out.u32(r.binding);
    auto kind = wire::bindings.encode(r.kind);
    if (!kind)
      return fail();
    out.u32(kind);
    out.u32(r.min_size);
    if (typed || sampling) {
      auto tag = wire::sampling.encode(r.sampling);
      if (!tag || !gpu::detail::valid_sampling(r.kind, r.sampling))
        return fail();
      out.u32(tag);
    }
    out.u32(static_cast<std::uint32_t>(r.fields.size()));
    for (const auto& f : r.fields) {
      if (!out.required_text(f.name) || f.lanes < 1 || f.lanes > 4)
        return fail();
      out.u32(f.offset);
      out.u32(f.element_size());
      out.u32(f.alignment());
      out.u32(f.stride);
      out.u32(f.count);
      {
        auto m = f.matrix;
        if (m != gpu::matrix_layout{} &&
            (!m.valid() || r.kind != gpu::binding_kind::uniform_buffer || !f.count ||
             f.scalar != scalar_kind::float32 || f.lanes != m.dimension || f.offset % 16 ||
             (f.count > 1 && !f.stride) ||
             (f.stride && (f.stride < f.element_size() || f.stride % 16)) ||
             f.size != std::uint64_t(f.count) * (f.stride ? f.stride : f.element_size()) ||
             std::uint64_t(f.offset) + f.size > r.min_size))
          return fail();
        auto scalar = wire::scalars.encode(f.scalar);
        if (!scalar)
          return fail();
        out.u32(m.dimension);
        out.u32(m.stride);
        out.u32(!m.dimension ? 0 : m.major == gpu::matrix_major::rows ? 1 : 2);
        out.u32(scalar);
        out.u32(f.lanes);
      }
    }
  }
  if (entry.constants.size() > 65536 ||
      (layout.execution == stage::compute && !entry.constants.empty()))
    return fail();
  out.u32(static_cast<std::uint32_t>(entry.constants.size()));
  for (std::size_t i = 0; i < entry.constants.size(); ++i) {
    auto c = entry.constants[i].view();
    if (c.id > 65535 || !out.required_text(c.name))
      return fail();
    for (std::size_t j = 0; j < i; ++j)
      if (entry.constants[j].id == c.id || entry.constants[j].name == c.name)
        return fail();
    out.u32(c.id);
    out.u32(wire::int32);
    out.u32(static_cast<std::uint32_t>(c.default_value));
  }
  if (!target->encode(code, out))
    return fail();
  auto digest = caors::sha256(out.data);
  if (digest.failed())
    return fail();
  out.data.insert(out.data.end(), digest.value().begin(), digest.value().end());
  return std::move(out.data);
}
} // namespace granit::shader_tools
