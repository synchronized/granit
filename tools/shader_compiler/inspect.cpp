// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <caors/containers/set.h>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace granit::cli {
namespace {
using shader_tools::stage;
const cli_target& describe(shader_format format) {
  for (auto& item : supported)
    if (item.format == format)
      return item;
  throw std::runtime_error("未知目标格式");
}

const char* stage_name(stage value) {
  switch (value) {
  case stage::vertex:
    return "vertex";
  case stage::fragment:
    return "fragment";
  case stage::compute:
    return "compute";
  }
  throw std::runtime_error("未知程序阶段");
}

}
void statistics(std::span<const shader_tools::library_program_info> programs,
                std::span<const std::byte> file) {
  auto reader = shader_tools::library_reader::load(file);
  if (reader.failed())
    throw std::runtime_error(reader.error().message.c_str());
  // 按物理载荷计数，别名和多个程序对同一阶段的引用只计一次。
  caors::set<std::uint32_t> seen;
  std::size_t code = 0;
  for (auto& target : supported) {
    std::size_t count = 0, stages = 0, bytes = 0;
    for (auto& p : programs) {
      if (p.format != target.format)
        continue;
      ++count;
      for (auto& ref : p.stages) {
        if (!seen.insert(ref.payload).second)
          continue;
        auto stage =
            reader.value().find({p.shader, p.program, p.format, p.selection}, ref.execution);
        if (!stage)
          throw std::runtime_error("归档缺少阶段");
        ++stages;
        bytes += stage->code.size();
      }
    }
    if (count)
      std::cout << target.name << " programs=" << count << " stages=" << stages << " code=" << bytes
                << '\n';
    code += bytes;
  }
  std::cout << "archive bytes=" << file.size() << " code=" << code
            << " metadata=" << file.size() - code << '\n';
}

void inspect(std::span<const shader_tools::library_program_info> programs) {
  auto hex = [](auto& data) {
    for (auto b : data)
      std::cout << std::hex << std::setfill('0') << std::setw(2) << std::to_integer<unsigned>(b);
    std::cout << std::dec;
  };
  for (auto& p : programs) {
    std::cout << std::quoted(p.shader) << ' ' << std::quoted(p.program) << ' '
              << describe(p.format).name << " key=";
    hex(p.selection);
    std::cout << '\n';
    for (auto& e : p.stages) {
      std::cout << "  " << stage_name(e.execution) << ' ' << std::quoted(e.alias) << ' '
                << std::quoted(e.entry) << " #" << e.payload << " sha256=";
      hex(e.digest);
      std::cout << '\n';
    }
  }
}
} // namespace granit::cli
