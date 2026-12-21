// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <granit/shader_tools/compiler.h>
#include <iomanip>
#include <stdexcept>

namespace granit_codegen {
inline void emit(std::ostream& out, std::string_view name,
                 const granit::shader_tools::portable_interface& info, bool entries_only = false) {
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
    case texture_2d:
      return "texture_2d";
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
    for (auto& r : info.resources)
      out << "  {" << r.group << ", " << r.binding << ", gpu::binding_kind::" << kind_name(r.kind)
          << ", gpu::shader_stage::" << stage_name << ", " << r.min_size << "},\n";
    out << "};\n";
  }
  bool members =
      std::ranges::any_of(info.resources, [](const auto& r) { return !r.fields.empty(); });
  if (members) {
    out << "inline constexpr gpu::shader_member " << name << "_members[] = {\n";
    for (auto& r : info.resources)
      for (auto& f : r.fields)
        out << "  {" << std::quoted(f.name) << ", " << r.group << ", " << r.binding << ", "
            << f.offset << ", " << f.element_size() << ", " << f.alignment() << ", " << f.stride
            << ", " << f.count << "},\n";
    out << "};\n";
  }
  out << "inline constexpr gpu::reflected_entry " << name << "_entries[] = {\n  {"
      << std::quoted(info.entry) << ", gpu::shader_stage::" << stage_name;
  if (!info.resources.empty())
    out << ", " << name << "_bindings";
  if (members)
    out << ", " << name << "_members";
  out << "}};\n";
  if (entries_only)
    return;
  out << "inline gpu::shader_artifact " << name
      << "_artifact(std::string_view label = " << std::quoted(name) << ") {\n"
      << "#ifdef __EMSCRIPTEN__\n  auto code = gpu::detail::shader_access::wgsl(" << name
      << "_text);\n"
      << "#else\n  auto code = gpu::detail::shader_access::validated_spirv(" << name
      << "_words);\n#endif\n"
      << "  return {label, code, gpu::shader_reflection::create(" << name
      << "_entries).value()};\n}\n";
}
} // namespace granit_codegen
