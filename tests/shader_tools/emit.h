// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <granit/shader_tools/compiler.h>
#include <iomanip>
#include <stdexcept>

namespace granit_codegen {
inline void emit(std::ostream& out, std::string_view name,
                 const granit::shader_tools::portable_interface& info) {
  using granit::shader_tools::stage;
  auto kind_name = [](granit::gpu::binding_kind kind) {
    using enum granit::gpu::binding_kind;
    switch (kind) {
    case uniform_buffer:
      return "uniform_buffer";
    case read_only_storage:
      return "read_only_storage";
    case storage_buffer:
      return "storage_buffer";
    case texture:
      return "texture";
    case sampler:
      return "sampler";
    }
    throw std::invalid_argument("无效绑定类型");
  };
  const char* stage_name = info.execution == stage::vertex     ? "vertex"
                           : info.execution == stage::fragment ? "fragment"
                           : info.execution == stage::compute
                               ? "compute"
                               : throw std::invalid_argument("无效入口阶段");
  if (!info.resources.empty()) {
    out << "inline constexpr gpu::shader_binding " << name << "_bindings[] = {\n";
    for (auto& r : info.resources) {
      out << "  {" << r.group << ", " << r.binding << ", gpu::binding_kind::" << kind_name(r.kind)
          << ", gpu::shader_stage::" << stage_name << ", " << r.min_size;
      const auto& sample = r.sampling;
      if (sample != granit::gpu::sampling_layout{}) {
        namespace gpu = granit::gpu;
        out << ", {gpu::view_dimension::"
            << (sample.dimension == gpu::view_dimension::cube       ? "cube"
                : sample.dimension == gpu::view_dimension::d2_array ? "d2_array"
                                                                    : "d2")
            << ", gpu::texture_sample_type::"
            << (sample.sample_type == gpu::texture_sample_type::depth ? "depth"
                                                                      : "filterable_float")
            << ", gpu::sampler_kind::"
            << (sample.sampler == gpu::sampler_kind::comparison ? "comparison" : "ordinary") << "}";
      }
      out << "},\n";
    }
    out << "};\n";
  }
  bool members =
      std::ranges::any_of(info.resources, [](const auto& r) { return !r.fields.empty(); });
  if (members) {
    out << "inline constexpr gpu::shader_member " << name << "_members[] = {\n";
    for (auto& r : info.resources)
      for (auto& f : r.fields) {
        out << "  {" << std::quoted(f.name) << ", " << r.group << ", " << r.binding << ", "
            << f.offset << ", " << f.element_size() << ", " << f.alignment() << ", " << f.stride
            << ", " << f.count;
        if (f.matrix.dimension)
          out << ", {" << f.matrix.dimension << ", " << f.matrix.stride << ", gpu::matrix_major::"
              << (f.matrix.major == granit::gpu::matrix_major::rows ? "rows" : "columns") << "}";
        else
          out << ", {}";
        using granit::gpu::scalar_kind;
        out << ", gpu::scalar_kind::"
            << (f.scalar == scalar_kind::float32 ? "float32"
                : f.scalar == scalar_kind::int32 ? "int32"
                                                 : "uint32")
            << ", " << f.lanes;
        out << "},\n";
      }
    out << "};\n";
  }
  out << "inline constexpr gpu::reflected_entry " << name << "_entries[] = {\n  {"
      << std::quoted(info.entry) << ", gpu::shader_stage::" << stage_name;
  if (!info.resources.empty())
    out << ", " << name << "_bindings";
  if (members)
    out << ", " << name << "_members";
  out << "}};\n";
}
} // namespace granit_codegen
