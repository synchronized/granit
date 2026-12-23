// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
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
