// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/map.h>
#include <filesystem>
#include <functional>
#include <granit/shader_tools/library.h>
#include <iosfwd>
#include <string>
#include <utility>
#include <vector>

namespace granit::cli {
namespace fs = std::filesystem;
using gpu::shader_format;
struct cli_target {
  shader_format format;
  std::string_view name;
  bool needs_tint;
};
inline constexpr cli_target supported[] = {{shader_format::spirv, "vulkan", false},
                                           {shader_format::wgsl, "webgpu", true}};

caors::string read(const fs::path& path);
void write_output(const fs::path& path, const std::function<void(std::ostream&)>& write);
using sources_map = caors::map<caors::string, caors::string, std::less<>>;
struct program {
  caors::string key;
  caors::vector<shader_tools::entry_request> entries;
  std::string_view vertex{}, fragment{};
};

std::string_view standard_inputs(const fs::path&, std::string_view features, sources_map&,
                                 caors::vector<program>&);
// 选项对象持有 CLI11 解析出的字符串，程序入口只在编译期间借用。
struct compile_options {
  std::string target, features;
  fs::path root, output, validator, optimizer;
  bool dependencies{};
  std::vector<std::string> tail;
  std::pair<std::string, std::string> compute, vertex, fragment;
};
void compile(const compile_options&, bool standard);
void statistics(std::span<const shader_tools::library_program_info>, std::span<const std::byte>);
void inspect(std::span<const shader_tools::library_program_info> programs);
void embed(std::span<const std::byte> bytes, const fs::path& header, std::string_view ns);
} // namespace granit::cli
