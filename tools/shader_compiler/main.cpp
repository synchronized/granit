// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../src/formats/shader/standard_program.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <filesystem>
#include <fstream>
#include <granit/shader_tools/compiler.h>
#include <granit/shader_tools/library.h>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {
using namespace granit::shader_tools;
namespace standard = granit::detail::standard_program;
namespace fs = std::filesystem;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}
using granit::gpu::shader_format;
struct cli_target {
  shader_format format;
  const char* name;
  const char* extension;
  bool needs_tint;
};
constexpr cli_target supported[] = {{shader_format::spirv, "vulkan", ".spv", false},
                                    {shader_format::wgsl, "webgpu", ".wgsl", true}};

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

caors::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取着色器 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}
void embed(std::span<const std::byte> bytes, const fs::path& header) {
  auto tmp = header;
  tmp += ".tmp";
  std::ofstream out(tmp, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out << "#pragma once\n#include <granit/gpu/shader_library.h>\n"
         "namespace standard_shaders {\ninline constexpr unsigned char bytes[] = {\n";
  unsigned column = 0;
  for (auto b : bytes)
    out << std::to_integer<unsigned>(b) << "," << (++column % 20 ? ' ' : '\n');
  out << "\n};\ninline auto archive() noexcept { return std::as_bytes(std::span(bytes)); }\n}\n";
  out.close();
  fs::rename(tmp, header);
}
void inspect(std::span<const std::byte> bytes, const char* header) {
  auto index = inspect_library(bytes);
  if (index.failed())
    throw std::runtime_error(index.error().message.c_str());
  if (header)
    return embed(bytes, header);
  auto hex = [](auto& data) {
    for (auto b : data)
      std::cout << std::hex << std::setfill('0') << std::setw(2) << std::to_integer<unsigned>(b);
    std::cout << std::dec;
  };
  for (auto& p : index.value()) {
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
enum class output_mode { archive, embedded, fixtures };
void standard_programs(const fs::path& headers, const fs::path& output, validation_tools tools,
                       std::string_view target, output_mode mode) {
  caors::vector<target_profile> targets;
  caors::vector<shader_format> formats;
  for (auto& item : supported) {
    if (target != "all" && target != item.name)
      continue;
    check(!item.needs_tint || !tools.tint.empty(), "缺少 Tint");
    targets.push_back({item.format, "portable"});
    formats.push_back(item.format);
  }
  check(!targets.empty(), "目标无效");
  struct combination {
    caors::string vertex, fragment;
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
  caors::map<caors::string, caors::string, std::less<>> sources;
  auto directory = headers / "granit/standard/slang";
  for (auto& p : programs) {
    for (auto& name : {p.vertex, p.fragment}) {
      auto file = name + ".slang";
      if (!sources.contains(file))
        sources.emplace(file, read(directory / file));
    }
  }
  for (auto name :
       {"effects", "environment", "shadow_filter", "ibl", "surface", "lighting", "pbr"}) {
    auto file = caors::string("granit/standard/slang/") + name + ".slangh";
    sources.emplace(file, read(headers / file));
  }
  caors::sha256_hasher hash;
  for (auto& [path, text] : sources) {
    check(hash.update(std::as_bytes(std::span(path.c_str(), path.size() + 1))).ok() &&
              hash.update(std::as_bytes(std::span(text.c_str(), text.size() + 1))).ok(),
          "标准源码摘要");
  }
  auto opened = build_session::open(
      {hash.digest(),
       [&](std::string_view path) -> build_result<std::optional<caors::string>> {
         auto found = sources.find(path);
         if (found == sources.end())
           return std::optional<caors::string>{};
         return std::optional{found->second};
       }},
      tools);
  check(opened.ok(), "标准着色器会话");
  auto& session = opened.value();
  caors::vector<program_artifact> artifacts;
  artifacts.reserve(std::size(programs));
  caors::vector<library_input> records;
  caors::map<caors::string, const entry_artifact*> generated;
  caors::map<caors::string, std::size_t> dependencies;
  for (auto& p : programs) {
    auto vs = p.vertex + ".slang", fs_name = p.fragment + ".slang";
    auto key = standard::name(p.vertex, p.fragment);
    auto require = [&](auto& result) -> auto& {
      if (result.failed())
        throw std::runtime_error(
            (key + " " + result.error().detail.location + " " + result.error().detail.message)
                .c_str());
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
    auto& result = artifacts.emplace_back(std::move(require(artifact)));
    records.push_back({standard::shader, result, p.vertex, p.fragment});
    dependencies.emplace(key, result.dependencies.size());
    check(result.targets.size() == targets.size(), "标准 Program 目标数量错误");
    for (auto& target_result : result.targets) {
      check(target_result.entries.size() == 2, "缺少标准阶段");
      for (auto& entry : target_result.entries) {
        check(entry.emitted_name == "main", "标准入口名变化");
        if (mode != output_mode::fixtures)
          continue;
        auto name = entry.source.execution == stage::vertex ? p.vertex : p.fragment;
        auto file = name + describe(target_result.profile.format).extension;
        generated.try_emplace(file, &entry);
      }
    }
  }
  auto archive = build_library(records, formats);
  if (archive.failed())
    throw std::runtime_error(archive.error().message.c_str());
  auto file_bytes = encode_library(archive.value());
  if (file_bytes.failed())
    throw std::runtime_error(file_bytes.error().message.c_str());
  fs::create_directories(output);
  std::ofstream binary(output / "standard.grshlib.tmp", std::ios::binary);
  binary.exceptions(std::ios::badbit | std::ios::failbit);
  binary.write(reinterpret_cast<const char*>(file_bytes.value().data()),
               static_cast<std::streamsize>(file_bytes.value().size()));
  binary.close();
  fs::rename(output / "standard.grshlib.tmp", output / "standard.grshlib");
  if (mode == output_mode::archive)
    return;
  embed(file_bytes.value(), output / "standard.h");
  if (mode != output_mode::fixtures)
    return;
  std::ofstream manifest(output / "dependencies.txt");
  manifest.exceptions(std::ios::badbit | std::ios::failbit);
  for (const auto& [key, count] : dependencies)
    manifest << key << ' ' << count << '\n';
  manifest.close();
  for (auto& [file, entry] : generated) {
    std::ofstream out(output / file, std::ios::binary);
    out.exceptions(std::ios::badbit | std::ios::failbit);
    std::visit(
        [&](const auto& data) {
          auto bytes = std::as_bytes(std::span(data));
          out.write(reinterpret_cast<const char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size()));
        },
        entry->code());
    out.close();
  }
}
} // namespace

int main(int argc, char** argv) try {
  std::string_view command = argc > 1 ? argv[1] : "";
  if (command == "inspect" || command == "embed") {
    check(argc == (command == "inspect" ? 3 : 4), "inspect <文件> 或 embed <文件> <输出头>");
    auto data = read(argv[2]);
    inspect(std::as_bytes(std::span(data)), argc == 4 ? argv[3] : nullptr);
  } else if (command == "build-library") {
    check((argc == 7 || argc == 8) && std::string_view(argv[2]) == "--target",
          "build-library --target vulkan|webgpu|all <include> <输出目录> <spirv-val> [Tint]");
    std::string_view target = argv[3];
    standard_programs(argv[4], argv[5], {argv[6], argc == 8 ? argv[7] : ""}, target,
                      output_mode::archive);
  } else {
    check(argc == 4 || argc == 5,
          "用法：granit_shader_compiler <include> <输出目录> <spirv-val> [Tint]");
    standard_programs(argv[1], argv[2], {argv[3], argc == 5 ? argv[4] : ""},
                      argc == 5 ? "all" : "vulkan",
                      argc == 5 ? output_mode::fixtures : output_mode::embedded);
  }
  return 0;
} catch (const std::exception& error) {
  std::cerr << error.what() << '\n';
  return 1;
}
