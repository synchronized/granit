// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../formats/shader/standard_program.h"
#include <granit/gpu/shader_library.h>

namespace granit::rendering::detail {
// 结果借用传入的库。归档缺少指定组合时不得退回独立阶段拼接。
inline gpu::shader_program::stages standard_stages(const gpu::shader_library& library,
                                                   std::string_view vertex,
                                                   std::string_view fragment) {
  if (!library.has_programs())
    return {library.find(vertex), library.find(fragment)};
  namespace standard = granit::detail::standard_program;
  auto name = standard::name(vertex, fragment);
  auto program = library.find_program({standard::shader, name, gpu::target_shader_format()});
  if (!program || !program->vertex || !program->fragment)
    return {};
  return {program->vertex, program->fragment};
}
} // namespace granit::rendering::detail
