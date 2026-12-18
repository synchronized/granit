// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "emit.h"
#include <filesystem>
#include <fstream>
#include <granit/shader_tools/compiler.h>
#include <iomanip>
#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace granit::shader_tools;
namespace fs = std::filesystem;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}
std::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取着色器 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}
void standard_programs(const fs::path& headers, const fs::path& output, validation_tools tools,
                       bool dual) {
  struct combination {
    std::string vertex, fragment;
  };
  const combination programs[] = {{"mesh", "forward"},
                                  {"mesh", "forward_blend"},
                                  {"mesh", "shadowed"},
                                  {"mesh", "shadowed_blend"},
                                  {"mesh", "ibl"},
                                  {"mesh", "ibl_blend"},
                                  {"mesh", "shadow_ibl"},
                                  {"mesh", "shadow_ibl_blend"},
                                  {"mesh", "cast"},
                                  {"mesh", "unlit"},
                                  {"sky_vertex", "sky"},
                                  {"fullscreen", "filmic"},
                                  {"fullscreen", "fxaa"},
                                  {"fullscreen", "encode_srgb"},
                                  {"canvas_vertex", "canvas_image"},
                                  {"canvas_vertex", "canvas_solid"},
                                  {"canvas_world", "canvas_solid"},
                                  {"pick_vertex", "canvas_solid"}};
  std::map<std::string, std::string, std::less<>> sources;
  auto directory = headers / "granit/standard/slang";
  for (auto& p : programs) {
    for (auto& name : {p.vertex, p.fragment}) {
      auto file = name + ".slang";
      if (!sources.contains(file))
        sources.emplace(file, read(directory / file));
    }
  }
  for (auto name : {"environment", "shadow_filter", "ibl", "surface", "lighting", "pbr"}) {
    auto file = std::string("granit/standard/slang/") + name + ".slangh";
    sources.emplace(file, read(headers / file));
  }
  caors::sha256_hasher hash;
  for (auto& [path, text] : sources) {
    check(hash.update(std::as_bytes(std::span(path.c_str(), path.size() + 1))).ok() &&
              hash.update(std::as_bytes(std::span(text.c_str(), text.size() + 1))).ok(),
          "标准源码摘要");
  }
  auto opened =
      build_session::open({hash.digest(),
                           [&](std::string_view path) -> build_result<std::optional<std::string>> {
                             auto found = sources.find(path);
                             if (found == sources.end())
                               return std::optional<std::string>{};
                             return std::optional{found->second};
                           }},
                          tools);
  check(opened.ok(), "标准着色器会话");
  auto& session = opened.value();
  target_profile profiles[] = {{target::spirv, "portable"}, {target::wgsl, "portable"}};
  auto targets = std::span(profiles).first(dual ? 2 : 1);
  std::map<std::string, entry_artifact> generated;
  std::map<std::string, std::size_t> dependencies;
  for (auto& p : programs) {
    auto vs = p.vertex + ".slang", fs_name = p.fragment + ".slang";
    auto key = p.vertex + "_" + p.fragment;
    auto require = [&](auto& result) -> auto& {
      if (result.failed())
        throw std::runtime_error(key + " " + result.error().detail.location + " " +
                                 result.error().detail.message);
      return result.value();
    };
    std::string_view roots[] = {vs, fs_name};
    entry_request entries[] = {{vs, "main", stage::vertex}, {fs_name, "main", stage::fragment}};
    analysis_case cases[] = {{"standard", {}, entries}};
    auto catalog = session.analyze(roots, cases);
    auto points = require(catalog).entries();
    program_selection selected[] = {{key, {points.begin(), points.end()}}};
    program_definition rules[] = {{{key, key}, {}, feature_scope::exact}};
    auto shader = session.resolve(
        catalog.value(),
        {import_kind::initial, pairing_source::settings, selected, {}, {{}, {}, {}, {}, rules}});
    auto plan = session.plan(require(shader), {key, {}, targets});
    auto artifact = session.compile(require(plan));
    auto& result = require(artifact);
    dependencies.emplace(key, result.dependencies.size());
    check(result.targets.size() == targets.size(), "标准 Program 目标数量错误");
    for (auto& target_result : result.targets) {
      check(target_result.entries.size() == 2, "缺少标准阶段");
      for (auto& entry : target_result.entries) {
        check(entry.emitted_name == "main", "标准入口名变化");
        auto name = entry.source.execution == stage::vertex ? p.vertex : p.fragment;
        auto file = name + (target_result.profile.format == target::spirv ? ".spv" : ".wgsl");
        auto [pos, added] = generated.try_emplace(file, std::move(entry));
        if (!added && (pos->second.code != entry.code || pos->second.layout != entry.layout))
          throw std::runtime_error(key + " 共享阶段不一致 " + file);
      }
    }
  }
  fs::create_directories(output);
  if (!dual) {
    std::ofstream out(output / "standard.h.tmp", std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out << "#pragma once\n#include <granit/gpu/shader_library.h>\n"
           "namespace standard_shaders {\nnamespace gpu = granit::gpu;\n";
    for (auto& [file, entry] : generated) {
      auto name = fs::path(file).stem().string();
      out << "inline constexpr std::uint32_t " << name << "_words[] = {\n";
      unsigned column = 0;
      for (auto word : std::get<0>(entry.code))
        out << word << "u," << (++column % 8 ? ' ' : '\n');
      out << "\n};\n";
      granit_codegen::emit(out, name, entry.layout, true);
    }
    out << "struct stage_data {\n  std::string_view name;\n"
           "  std::span<const std::uint32_t> words;\n"
           "  std::span<const gpu::reflected_entry> entries;\n};\n"
           "inline constexpr stage_data stages[] = {\n";
    for (auto& item : generated) {
      auto name = fs::path(item.first).stem().string();
      out << "  {" << std::quoted(name) << ", " << name << "_words, " << name << "_entries},\n";
    }
    out << "};\n}\n";
    out.close();
    fs::rename(output / "standard.h.tmp", output / "standard.h");
    return;
  }
  std::ofstream manifest(output / "dependencies.txt");
  manifest.exceptions(std::ios::badbit | std::ios::failbit);
  for (const auto& [key, count] : dependencies)
    manifest << key << ' ' << count << '\n';
  manifest.close();
  for (auto& [file, entry] : generated) {
    std::ofstream out(output / file, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    if (auto* words = std::get_if<0>(&entry.code))
      out.write(reinterpret_cast<const char*>(words->data()),
                static_cast<std::streamsize>(words->size() * 4));
    else
      out << std::get<1>(entry.code);
    out.close();
  }
}
} // namespace

int main(int argc, char** argv) try {
  check(argc == 4 || argc == 5,
        "用法：granit_shader_compiler <include> <输出目录> <spirv-val> [Tint]");
  standard_programs(argv[1], argv[2], {argv[3], argc == 5 ? argv[4] : ""}, argc == 5);
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
