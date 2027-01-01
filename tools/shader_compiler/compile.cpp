// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../src/shader_tools/artifact.h"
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

program custom_program(const compile_options& options, const std::string& name) {
  program p{caors::string(name.data(), name.size()), {}};
  auto add = [&](const auto& entry, stage kind) {
    check(!entry.first.empty() && !entry.second.empty(), "缺少阶段文件或入口");
    p.entries.push_back({entry.first, entry.second, kind});
  };
  if (!options.compute.first.empty()) {
    add(options.compute, stage::compute);
  } else {
    add(options.vertex, stage::vertex);
    add(options.fragment, stage::fragment);
  }
  return p;
}

program_artifact build(build_session& session, shader_tools::detail::validation_cache* cache,
                       const program& p, std::span<const target_profile> targets) {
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
  auto artifact = cache ? cache->compile(require(plan)) : session.compile(require(plan));

  return std::move(require(artifact));
}
}

void compile(const compile_options& options, bool builtin) {
  const auto& target = options.target;
  const auto& root = options.root;
  const auto& output = options.output;
  check(output.extension() == ".grshlib", "输出文件须使用 .grshlib 扩展名");
  validation_tools tools{options.validator, {}};
  check(options.optimizer.empty() || target != "webgpu", "仅 WebGPU 输出不使用 spirv-opt");
  tools.spirv_opt = options.optimizer;
  std::span<const std::string> args(options.tail);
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
    shader = standard_inputs(root, options.features, sources, programs);
  } else {
    check(args.size() == 2, "需要 Shader 名称和程序名，WebGPU 目标须在其前提供 Tint");
    shader = args.front();
    programs.push_back(custom_program(options, args[1]));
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

  shader_tools::detail::validation_cache cache{session};
  for (auto& p : programs) {
    auto& result = artifacts.emplace_back(build(session, builtin ? &cache : nullptr, p, targets));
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
  if (!options.dependencies)
    return;
  for (auto& artifact : artifacts)
    for (auto& dep : artifact.dependencies)
      std::cout << std::quoted(artifact.key.program) << ' ' << std::quoted(dep.path) << '\n';
}
} // namespace granit::cli
