// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

namespace granit::cli {
caors::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取着色器 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}

void write_output(const fs::path& path, const std::function<void(std::ostream&)>& write) {
  if (path.has_parent_path())
    fs::create_directories(path.parent_path());

  // 在输出所在卷独占临时目录，避免并行编译或同名临时文件互相覆盖。
  std::random_device random;
  const auto dir = path.parent_path() / (".granit-" + std::to_string(random()));
  const auto file = dir / "output";
  if (!fs::create_directory(dir))
    throw std::runtime_error("无法创建临时输出目录");
  struct cleanup {
    const fs::path& dir;
    const fs::path& file;
    ~cleanup() {
      std::error_code ignored;
      fs::remove(file, ignored);
      fs::remove(dir, ignored);
    }
  } guard{dir, file};
  std::ofstream out(file, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  write(out);
  out.close();
  fs::rename(file, path);
}
} // namespace granit::cli

int main(int argc, char** argv) try {
  using namespace granit;
  std::string_view command = argc > 1 ? argv[1] : "";
  if (command == "compile" || command == "standard") {
    cli::compile(std::span(argv, static_cast<std::size_t>(argc)).subspan(2), command == "standard");
  } else if (command == "inspect" || command == "embed") {
    const bool named =
        command == "embed" && argc == 6 && std::string_view(argv[4]) == "--namespace";
    const bool stats = command == "inspect" && argc == 4 && std::string_view(argv[2]) == "--stats";
    if (!stats && !named && argc != (command == "inspect" ? 3 : 4))
      throw std::runtime_error(
          "inspect [--stats] <文件> 或 embed <文件> <输出头> [--namespace <名称>]");
    if (command == "embed" && cli::fs::exists(argv[3]) && cli::fs::equivalent(argv[2], argv[3]))
      throw std::runtime_error("输出头不能覆盖输入归档");
    auto data = cli::read(argv[stats ? 3 : 2]);
    auto bytes = std::as_bytes(std::span(data));
    auto index = shader_tools::inspect_library(bytes);
    if (index.failed())
      throw std::runtime_error(index.error().message.c_str());
    if (stats)
      cli::statistics(index.value(), bytes);
    else if (command == "inspect")
      cli::inspect(index.value());
    else
      cli::embed(bytes, argv[3], named ? argv[5] : "standard_shaders");
  } else {
    throw std::runtime_error("用法：granit_shader_compiler compile|standard|inspect|embed ...");
  }
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
