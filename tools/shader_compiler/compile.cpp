// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <algorithm>
#include <granit/shader_tools/compiler.h>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace granit::cli {
namespace {
using namespace granit::shader_tools;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}

program custom_program(std::span<char*> args) {
  check(args.size() == 4 || args.size() == 7, "需要 <程序名> --compute <文件> <入口> 或 <程序名> "
                                              "--vertex <文件> <入口> --fragment <文件> <入口>");
  program p{args[0], {}};
  if (args.size() == 4) {
    check(std::string_view(args[1]) == "--compute", "计算程序需要 --compute");
    p.entries.push_back({args[2], args[3], stage::compute});
  } else {
    check(std::string_view(args[1]) == "--vertex" && std::string_view(args[4]) == "--fragment",
          "图形程序需要 --vertex 和 --fragment");
    p.entries.push_back({args[2], args[3], stage::vertex});
    p.entries.push_back({args[5], args[6], stage::fragment});
  }
  return p;
}

program_artifact build(build_session& session, const program& p,
                       std::span<const target_profile> targets) {
  auto& key = p.key;
  auto require = [&](auto& result) -> auto& {
    if (result.failed())
      throw std::runtime_error(
          (key + " " + result.error().detail.location + " " + result.error().detail.message)
              .c_str());
    return result.value();
  };

  caors::vector<std::string_view> roots;
  for (auto& e : p.entries)
    if (std::ranges::find(roots, e.module) == roots.end())
      roots.push_back(e.module);
  analysis_case cases[] = {{"explicit", {}, p.entries}};
  auto catalog = session.analyze(roots, cases);
  auto points = require(catalog).entries();
  program_selection selected[] = {{key, {}}};
  for (auto& e : p.entries) {
    auto matches = [&](const auto& point) {
      return point.module == e.module && point.function == e.function &&
             point.execution == e.execution;
    };
    check(std::ranges::count_if(points, matches) == 1, "指定入口缺失或不唯一");
    selected[0].entries.push_back(*std::ranges::find_if(points, matches));
  }
  program_definition rules[] = {{{key, key}, {}, feature_scope::exact}};
  auto shader = session.resolve(
      catalog.value(),
      {import_kind::initial, pairing_source::settings, selected, {}, {{}, {}, {}, {}, rules}});
  auto plan = session.plan(require(shader), {key, {}, targets});
  auto artifact = session.compile(require(plan));

  return std::move(require(artifact));
}
}

void compile(std::span<char*> args, bool builtin) {
  bool dependencies = false;
  fs::path optimizer;
  std::string_view features;
  while (!args.empty() && std::string_view(args.front()) != "--target") {
    std::string_view option = args.front();
    args = args.subspan(1);
    if (option == "--dependencies" && !dependencies) {
      dependencies = true;
    } else if (option == "--spirv-opt" && optimizer.empty() && !args.empty()) {
      optimizer = args.front();
      check(optimizer.is_absolute(), "spirv-opt 需要绝对路径");
      args = args.subspan(1);
    } else if (option == "--features" && builtin && features.empty() && !args.empty()) {
      features = args.front();
      check(!features.empty(), "标准功能列表不能为空");
      args = args.subspan(1);
    } else {
      throw std::runtime_error("未知或重复的构建选项，或缺少参数：" + std::string(option));
    }
  }
  check(args.size() >= 5 && std::string_view(args[0]) == "--target",
        "--target vulkan|webgpu|both <源码根> <输出文件> <spirv-val> [Tint]");
  std::string_view target = args[1];
  fs::path root = args[2], output = args[3];
  check(output.extension() == ".grshlib", "输出文件须使用 .grshlib 扩展名");
  validation_tools tools{args[4], {}};
  check(optimizer.empty() || target != "webgpu", "仅 WebGPU 输出不使用 spirv-opt");
  tools.spirv_opt = std::move(optimizer);
  args = args.subspan(5);
  caors::vector<target_profile> targets;
  caors::vector<shader_format> formats;
  for (auto item : supported) {
    if (target != "both" && target != item.name)
      continue;
    if (item.needs_tint) {
      check(!args.empty(), "缺少 Tint");
      tools.tint = args.front();
      args = args.subspan(1);
    }
    targets.push_back({item.format, "portable"});
    formats.push_back(item.format);
  }
  check(!targets.empty(), "目标无效");
  sources_map sources;
  caors::vector<program> programs;
  std::string_view shader;
  if (builtin) {
    check(args.empty(), "standard 参数过多");
    shader = standard_inputs(root, features, sources, programs);
  } else {
    check(!args.empty(), "需要 Shader 名称和程序描述");
    shader = args.front();
    programs.push_back(custom_program(args.subspan(1)));
    for (auto& file : fs::recursive_directory_iterator(root)) {
      auto ext = file.path().extension();
      if ((ext == ".slang" || ext == ".slangh") && !file.is_symlink() && file.is_regular_file()) {
        auto key = file.path().lexically_relative(root).generic_string();
        sources.emplace(caors::string(key.data(), key.size()), read(file.path()));
      }
    }
  }
  caors::sha256_hasher hash;
  for (auto& [path, text] : sources) {
    check(hash.update(std::as_bytes(std::span(path.c_str(), path.size() + 1))).ok() &&
              hash.update(std::as_bytes(std::span(text.c_str(), text.size() + 1))).ok(),
          "源码摘要");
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
  check(opened.ok(), "无法创建着色器会话，请检查验证工具");
  auto& session = opened.value();
  caors::vector<program_artifact> artifacts;
  artifacts.reserve(std::size(programs));
  caors::vector<library_input> records;

  for (auto& p : programs) {
    auto& result = artifacts.emplace_back(build(session, p, targets));
    if (builtin) {
      for (auto& t : result.targets)
        for (auto& e : t.entries)
          check(e.emitted_name == "main", "标准入口名变化");
    }
    records.push_back({shader, result, p.vertex, p.fragment});
  }
  auto archive = build_library(records, formats);
  if (archive.failed())
    throw std::runtime_error(archive.error().message.c_str());
  auto file_bytes = encode_library(archive.value());
  if (file_bytes.failed())
    throw std::runtime_error(file_bytes.error().message.c_str());

  write_output(output, [&](std::ostream& binary) {
    binary.write(reinterpret_cast<const char*>(file_bytes.value().data()),
                 static_cast<std::streamsize>(file_bytes.value().size()));
  });
  if (!dependencies)
    return;
  for (auto& artifact : artifacts)
    for (auto& dep : artifact.dependencies)
      std::cout << std::quoted(artifact.key.program) << ' ' << std::quoted(dep.path) << '\n';
}
} // namespace granit::cli
