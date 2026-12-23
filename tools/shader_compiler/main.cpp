// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace granit::cli {
caors::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取着色器 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}
} // namespace granit::cli

int main(int argc, char** argv) try {
  using namespace granit;
  std::string_view command = argc > 1 ? argv[1] : "";
  if (command == "compile" || command == "standard") {
    cli::compile(std::span(argv, static_cast<std::size_t>(argc)).subspan(2), command == "standard");
  } else if (command == "inspect" || command == "embed") {
    if (argc != (command == "inspect" ? 3 : 4))
      throw std::runtime_error("inspect <文件> 或 embed <文件> <输出头>");
    auto data = cli::read(argv[2]);
    auto bytes = std::as_bytes(std::span(data));
    auto index = shader_tools::inspect_library(bytes);
    if (index.failed())
      throw std::runtime_error(index.error().message.c_str());
    if (command == "inspect")
      cli::inspect(index.value());
    else
      cli::embed(bytes, argv[3]);
  } else {
    throw std::runtime_error("用法：granit_shader_compiler compile|standard|inspect|embed ...");
  }
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
