// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <CLI/CLI.hpp>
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
  CLI::App app{"Granit 离线着色器工具"};
  app.require_subcommand(1);
  auto* standard = app.add_subcommand("standard", "构建标准着色器库");
  auto* compile = app.add_subcommand("compile", "构建自定义 Slang 程序");
  auto* inspect = app.add_subcommand("inspect", "查看归档和程序信息");
  auto* embed = app.add_subcommand("embed", "生成 C++ 嵌入头");
  cli::compile_options options;
  auto nonempty = [](const std::string& s) { return s.empty() ? "参数不能为空" : ""; };
  for (auto* cmd : {standard, compile}) {
    cmd->add_option("--target", options.target, "vulkan / webgpu / both")->required();
    cmd->add_option("root,--input", options.root, "Slang 源码根目录")->required();
    cmd->add_option("output,--output", options.output, "输出 .grshlib 文件")->required();
    cmd->add_option("validator,--spirv-val", options.validator, "spirv-val 路径")->required();
    cmd->add_flag("--dependencies", options.dependencies, "输出源码依赖")
        ->disable_flag_override()
        ->multi_option_policy(CLI::MultiOptionPolicy::Throw);
    cmd->add_option("--spirv-opt", options.optimizer, "spirv-opt 绝对路径")
        ->check([](const std::string& path) {
          return cli::fs::path(path).is_absolute() ? "" : "spirv-opt 需要绝对路径";
        });
  }
  standard->add_option("--features", options.features, "逗号分隔的标准功能")->check(nonempty);
  standard->add_option("tint", options.tail, "WebGPU 和 both 需要 Tint")->expected(1);
  compile->add_option("program", options.tail, "[Tint] Shader 名称 程序名")
      ->required()
      ->expected(2, 3);
  auto* compute = compile->add_option("--compute", options.compute, "计算阶段文件和入口");
  auto* vertex = compile->add_option("--vertex", options.vertex, "顶点阶段文件和入口");
  auto* fragment = compile->add_option("--fragment", options.fragment, "片元阶段文件和入口");
  vertex->needs(fragment)->excludes(compute);
  fragment->needs(vertex)->excludes(compute);
  cli::fs::path input, header;
  std::string ns = "standard_shaders";
  bool stats = false;
  inspect->add_option("input", input, "输入着色器库")->required();
  inspect->add_flag("--stats", stats, "统计归档大小")
      ->disable_flag_override()
      ->multi_option_policy(CLI::MultiOptionPolicy::Throw);
  embed->add_option("input", input, "输入着色器库")->required();
  embed->add_option("header", header, "输出头文件")->required();
  embed->add_option("--namespace", ns, "C++ 命名空间")->check(nonempty);
  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError& error) {
    return app.exit(error) == 0 ? 0 : 1;
  }
  if (*compile || *standard) {
    cli::compile(options, standard->parsed());
  } else {
    if (*embed && cli::fs::exists(header) && cli::fs::equivalent(input, header))
      throw std::runtime_error("输出头不能覆盖输入归档");
    auto data = cli::read(input);
    auto bytes = std::as_bytes(std::span(data));
    auto index = shader_tools::inspect_library(bytes);
    if (index.failed())
      throw std::runtime_error(index.error().message.c_str());
    if (stats)
      cli::statistics(index.value(), bytes);
    else if (*inspect)
      cli::inspect(index.value());
    else
      cli::embed(bytes, header, ns);
  }
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
