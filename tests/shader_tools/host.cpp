// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "emit.h"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <granit/shader_tools/compiler.h>
#include <iomanip>
#include <iostream>
#include <map>
#include <stdexcept>
#include <type_traits>

namespace {
using namespace granit::shader_tools;
namespace fs = std::filesystem;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}
// 同一份根源码，依赖更新改变输出通道。只有完整编译成功的版本才交付设备测试。
void reload_assets(validation_tools tools, const fs::path& path) {
  const target_profile targets[] = {{target::spirv, "portable"}, {target::wgsl, "portable"}};
  std::string_view roots[] = {"reload.slang"};
  std::string dependency;
  tools.revision = caors::sha256_digest{};
  program_cache cache(2);
  auto build = [&] {
    auto reader = [&](std::string_view file) -> build_result<std::optional<std::string>> {
      if (file == roots[0])
        return std::optional<std::string>{R"(
#include "color.slangh"
struct Params { float4 tint; };
[[vk::binding(0,0)]] ConstantBuffer<Params> params;
[SpecializationConstant] const int vertex_shift = -1;
[shader("vertex")] float4 vs(uint i:SV_VertexID):SV_Position {
  return float4(float2((i<<1)&2,i&2)*2.0+float(vertex_shift),0,1);
}
[SpecializationConstant] const int sample_count = 4;
[shader("fragment")] float4 fs<let Enabled:bool>():SV_Target {
  if (sample_count == 8) return float4(0,1,1,1);
  if (sample_count != 4) return float4(0,0,0,1);
  return Enabled ? shade(params.tint) : float4(0,1,0,1);
}
)"};
      if (file == "color.slangh")
        return std::optional{dependency};
      return std::optional<std::string>{};
    };
    auto session = build_session::open({{}, reader}, tools).value();
    auto catalog = session.analyze(roots).value();
    auto shader = session.resolve(catalog, {}).value();
    generic_argument args[] = {true};
    entry_specialization stages[] = {{stage::fragment, args}};
    auto plan = session.plan(shader, {"default", {}, targets, stages}).value();
    return cache.compile(session, plan);
  };
  dependency = "float4 shade(float4 c){return c;}";
  auto old = build().value();
  auto invalid = tools;
  invalid.tint.clear();
  // 保持源码可分析，在校验阶段模拟工具失败，随后重新读取旧版本。
  std::swap(tools, invalid);
  dependency = "float4 shade(float4 c){return c.bgra;}";
  check(build().failed(), "无效候选意外交付");
  std::swap(tools, invalid);
  dependency = "float4 shade(float4 c){return c;}";
  check(build().value().artifact == old.artifact, "失败覆盖旧缓存");
  dependency = "float4 shade(float4 c){return c.bgra;}";
  auto next = build().value();
  check(!next.reused && next.artifact != old.artifact, "未重编译依赖");
  std::ofstream out(path);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out << "#define GRANIT_TEST_RELOAD_STAGES 1\nnamespace reload_stages {\n";
  for (auto& version : {old.artifact, next.artifact}) {
    std::string name = version == old.artifact ? "original" : "updated";
    std::string rows;
    for (auto& target : version->targets) {
      for (auto& entry : target.entries) {
        const bool vertex = entry.source.execution == stage::vertex;
        check(entry.constants.size() == 1 &&
                  entry.constants.front().name == (vertex ? "vertex_shift" : "sample_count") &&
                  entry.constants.front().default_value == (vertex ? -1 : 4),
              "特化项跨阶段泄漏或默认值错误");
        auto invalid_entry = entry;
        invalid_entry.constants.push_back(entry.constants.front());
        check(encode_stage(invalid_entry).failed(), "重复特化项被编码");
        auto id =
            name + entry.emitted_name + (target.profile.format == target::spirv ? "spv" : "wgsl");
        out << "inline constexpr unsigned char " << id << "[] = {";
        auto bytes = encode_stage(entry).value();
        for (std::size_t i = 0; i < bytes.size(); ++i)
          out << (i % 24 ? " " : "\n") << std::to_integer<unsigned>(bytes[i]) << ",";
        out << "};\n";
        rows += "{\"" + entry.emitted_name + "\", std::as_bytes(std::span(" + id + "))},\n";
      }
    }
    out << "inline const granit::gpu::encoded_shader " << name << "[] = {\n" << rows << "};\n";
  }
  out << "}\n";
}
void program_cache_contract(validation_tools tools) {
  const target_profile both[] = {{target::wgsl, "portable"}, {target::spirv, "portable"}};
  const target_profile reversed[] = {both[1], both[0]};
  std::string_view roots[] = {"main.slang"};
  std::string palette = "public float4 shade() { return 1; }";
  bool unreadable = false, missing = false, preferred = false;
  std::function<void()> callback;
  auto reader = [&](std::string_view path) -> build_result<std::optional<std::string>> {
    if (callback)
      callback();
    if (path == roots[0])
      return std::optional<std::string>{R"(
import palette_color;
[shader("vertex")] float4 vs():SV_Position {return 1;}
[shader("fragment")] float4 fs():SV_Target {return shade();}
)"};
    // Slang 查找 palette_color 时先尝试同名文件，再退回连字符文件。
    if (preferred && path == "palette_color.slang")
      return std::optional{palette};
    if (!missing && path == "palette-color.slang") {
      if (unreadable)
        throw std::runtime_error("无法读取修订");
      return std::optional{palette};
    }
    return std::optional<std::string>{};
  };
  auto take = [](auto result) {
    if (result.failed())
      throw std::runtime_error(result.error().detail.location + " " +
                               result.error().detail.message);
    return std::move(result).value();
  };
  auto open = [&](validation_tools validators) {
    return take(build_session::open({{}, reader}, validators));
  };
  auto plan = [&](build_session& session, std::span<const target_profile> targets) {
    auto catalog = take(session.analyze(roots));
    auto shader = take(session.resolve(catalog, {}));
    return take(session.plan(shader, {"default", {}, targets}));
  };
  program_cache cache(2);
  auto local = open(tools);
  auto first = plan(local, both);
  auto original = take(cache.compile(local, first));
  check(!original.reused && original.artifact->targets.size() == 2, "首次编译");
  auto moved = std::move(local);
  check(cache.compile(local, first).failed(), "已移动会话命中");
  auto again = take(cache.compile(moved, plan(moved, reversed)));
  check(again.reused && again.artifact == original.artifact, "目标规范化或会话移动");
  auto other = open(tools);
  check(cache.compile(other, first).failed() &&
            !take(cache.compile(other, plan(other, both))).reused,
        "未锁定工具链跨会话复用");
  tools.revision = caors::sha256_digest{};
  auto cook = [&](validation_tools validators) {
    auto worker = open(validators);
    auto rebuilt = plan(worker, both);
    return take(cache.compile(worker, rebuilt));
  };
  auto locked = cook(tools);
  check(!locked.reused && cook(tools).artifact == locked.artifact, "工作会话重建计划");
  auto worker = open(tools);
  auto current = plan(worker, both);
  check(!std::async(std::launch::async, [&] { return cache.compile(worker, current).ok(); }).get(),
        "跨线程命中");
  bool rejected = false;
  callback = [&] {
    rejected = cache.compile(worker, current).failed() && worker.compile(current).failed();
  };
  check(take(cache.compile(worker, current)).reused && rejected, "读取器重入");
  callback = {};
  unreadable = true;
  auto error = cache.compile(worker, current);
  check(error.failed() && error.error().where == step::read &&
            error.error().detail.location == "palette-color.slang",
        "读取错误返回旧制品");
  unreadable = false;
  missing = true;
  auto changed = cache.compile(worker, current);
  check(changed.failed() && changed.error().where == step::read, "已删除的依赖未失效");
  missing = false;
  preferred = true;
  auto added = cache.compile(worker, current);
  check(added.failed() && added.error().where == step::read &&
            added.error().detail.location == "palette_color.slang",
        "新增优先路径未失效");
  auto preferred_build = cook(tools);
  check(!preferred_build.reused && std::ranges::any_of(preferred_build.artifact->dependencies,
                                                       [](const auto& file) {
                                                         return file.path == "palette_color.slang";
                                                       }),
        "新会话未选择新增的优先路径");
  preferred = false;
  auto invalid = tools;
  invalid.tint.clear();
  auto broken = open(invalid);
  auto failed = cache.compile(broken, plan(broken, both));
  check(failed.failed() && failed.error().where == step::validate, "验证器缺失");
  check(take(cache.compile(worker, current)).artifact == locked.artifact, "失败覆盖旧快照");
  auto single = plan(worker, {both + 1, 1});
  check(!take(cache.compile(worker, single)).reused && take(cache.compile(worker, current)).reused,
        "目标集合或最近使用顺序");
  auto updated = tools;
  updated.revision->front() = std::byte{1};
  auto version = cook(updated);
  check(!version.reused && version.artifact->fingerprint != locked.artifact->fingerprint &&
            take(cache.compile(worker, current)).reused &&
            !take(cache.compile(worker, single)).reused,
        "工具版本或淘汰错误");
  palette = "public float4 shade() { return 0; }";
  auto stale = cache.compile(worker, current);
  check(stale.failed() && stale.error().where == step::read, "同一修订的正文变化未被拒绝");
  auto edited = cook(tools);
  check(!edited.reused && edited.artifact->targets.size() == 2, "import 变更后未重建双目标");
  for (std::size_t i = 0; i < 2; ++i) {
    const auto& before = locked.artifact->targets[i];
    const auto& after = edited.artifact->targets[i];
    check(before.entries.size() == 2 && after.entries.size() == 2 &&
              before.profile.format == after.profile.format && before.digest != after.digest &&
              before.entries[1].source.execution == stage::fragment &&
              after.entries[1].source.execution == stage::fragment &&
              before.entries[1].code != after.entries[1].code,
          "import 变更未更新片元代码或覆盖了旧快照");
  }
  program_cache disabled(0);
  auto fresh = open(tools);
  auto uncached = plan(fresh, both);
  check(!take(disabled.compile(fresh, uncached)).reused &&
            !take(disabled.compile(fresh, uncached)).reused,
        "零容量缓存");
}

void portable_budget_contract() {
  portable_interface layout{"main", stage::fragment, {}, {}};
  for (auto [kind, limit] :
       {std::pair{resource_kind::uniform, 12u}, std::pair{resource_kind::texture_2d, 16u},
        std::pair{resource_kind::sampler, 16u}, std::pair{resource_kind::read_only_storage, 4u}}) {
    layout.target = kind == resource_kind::read_only_storage ? stage::vertex : stage::fragment;
    layout.resources.clear();
    for (unsigned i = 0; i < limit; ++i)
      layout.resources.push_back({i % 4, i, kind, {}});
    check(validate_portable_budget(layout).ok(), "阶段额度边界");
    layout.resources.push_back({0, limit, kind, {}});
    auto excess = validate_portable_budget(layout);
    check(excess.failed() && excess.error().location == "main [0][" + std::to_string(limit) + "]",
          "跨组资源未累计或位置错误");
  }
  layout.target = stage::compute;
  layout.workgroup[0] = 2;
  layout.workgroup[1] = 1;
  layout.workgroup[2] = 64;
  layout.resources = {{0, 0, resource_kind::storage, {}, {}, 134217728},
                      {0, 1, resource_kind::uniform, {}, {}, 16384}};
  check(validate_portable_budget(layout).ok(), "计算范围上界");
  for (auto& r : layout.resources) {
    ++r.min_size;
    check(validate_portable_budget(layout).failed(), "缓冲区超限");
    --r.min_size;
  }
  layout.resources.front().group = 1;
  check(validate_portable_budget(layout).failed(), "计算管线不能绑定第二组");
  layout.resources.clear();
  for (auto x : {0u, 3u, UINT32_MAX}) {
    layout.workgroup[0] = x;
    check(validate_portable_budget(layout).failed(), "工作组非法尺寸");
  }
  layout.workgroup[0] = 1;
  layout.workgroup[2] = 65;
  check(validate_portable_budget(layout).failed(), "工作组 Z 超限");
}

void artifacts(validation_tools tools) {
  portable_budget_contract();
  const std::string vertex = R"(
struct Out {float4 position:SV_Position; float2 uv:TEXCOORD0;};
[shader("vertex")] Out vs(uint i:SV_VertexID){Out o;o.position=float4(i,0,0,1);o.uv=float2(i,1);return o;}
)";
  const std::string fragment = R"(
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target{return float4(uv,0,1);}
)";
  const target_profile both[] = {{target::wgsl, "portable"}, {target::spirv, "portable"}};
  auto build = [](std::string a, std::string b, std::span<const target_profile> targets,
                  validation_tools validators) {
    source_snapshot snapshot{
        {}, [&](std::string_view path) -> build_result<std::optional<std::string>> {
          if (path == "first.slang")
            return std::optional{a};
          if (path == "second.slang")
            return std::optional{b};
          return std::optional<std::string>{};
        }};
    auto opened = build_session::open(snapshot, validators);
    auto& session = opened.value();
    std::string_view roots[] = {"first.slang", "second.slang"};
    auto catalog = session.analyze(std::span(roots).first(b.empty() ? 1 : 2));
    if (catalog.failed())
      throw std::runtime_error(catalog.error().detail.message);
    auto shader = session.resolve(catalog.value(), {});
    if (shader.failed())
      throw std::runtime_error(shader.error().detail.message);
    auto plan = session.plan(shader.value(), {"default", {}, targets});
    if (plan.failed())
      throw std::runtime_error(plan.error().detail.message);
    auto foreign = build_session::open(snapshot, validators);
    check(foreign.value().compile(plan.value()).failed(), "跨会话编译");
    auto sources = std::span(roots).first(b.empty() ? 1 : 2);
    auto full = session.compile(plan.value());
    auto simple = session.compile_program(sources, targets);
    check(full.ok() == simple.ok(), "默认 Program 编译结果不一致");
    if (full.ok()) {
      check(full.value().targets.size() == simple.value().targets.size(), "目标数不一致");
      for (std::size_t i = 0; i < full.value().targets.size(); ++i) {
        const auto& a1 = full.value().targets[i].entries;
        const auto& a2 = simple.value().targets[i].entries;
        check(a1.size() == a2.size(), "入口数不一致");
        for (std::size_t j = 0; j < a1.size(); ++j)
          check(encode_stage(a1[j]).value() == encode_stage(a2[j]).value(), "阶段制品不一致");
      }
    } else {
      check(full.error().where == simple.error().where, "诊断阶段不一致");
    }
    check(session.compile_program(sources, {}).failed(), "空目标列表");
    return simple;
  };
  auto require = [](const auto& result) {
    if (result.failed())
      throw std::runtime_error(result.error().detail.location + " " +
                               result.error().detail.message);
  };
  auto linked = build(vertex + fragment, "", both, tools);
  require(linked);
  auto& result = linked.value();
  for (const auto& output : result.targets) {
    for (auto entry : output.entries) {
      auto encoded = encode_stage(entry);
      check(encoded.ok() && encode_stage(entry).value() == encoded.value(), "阶段编码不确定");
      entry.emitted_name.clear();
      check(encode_stage(entry).failed(), "入口不一致仍能编码");
    }
  }
  check(result.targets.size() == 2 && result.targets[0].entries.size() == 2 &&
            result.targets[1].entries.size() == 2 &&
            !std::get<0>(result.targets[0].entries[0].code).empty() &&
            !std::get<1>(result.targets[1].entries[1].code).empty() &&
            result.targets[0].entries[0].emitted_name == "vs" &&
            result.targets[1].entries[1].emitted_name == "fs",
        "双端图形输出");
  // 源码显式特化混排的类型和值形参。零和 false 都是有效实参。
  auto specialize =
      [&](std::string args) {
        return build(vertex, R"(
T select_value<T, let Channel : int, let Flip : bool>(T a, T b) {
  if (Flip) return Channel == 0 ? b : a;
  return Channel == 0 ? a : b;
}
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target {
  return select_value<)" + args + R"(>(float4(uv,0,1), float4(1,0,uv));
})",
                     both, tools);
      };
  auto original = specialize("float4, 0, false");
  auto channel = specialize("float4, 1, false");
  auto flipped = specialize("float4, 0, true");
  require(original);
  require(channel);
  require(flipped);
  for (std::size_t i = 0; i < 2; ++i) {
    const auto& entry = original.value().targets.at(i).entries.at(1);
    const auto& other = channel.value().targets.at(i).entries.at(1);
    const auto& flip = flipped.value().targets.at(i).entries.at(1);
    check(entry.source.execution == stage::fragment && entry.code != other.code &&
              entry.code != flip.code && entry.layout.resources == other.layout.resources &&
              entry.layout.resources == flip.layout.resources,
          "泛型特化未改变目标代码或意外改变了绑定");
  }
  {
    auto reader = [&](std::string_view path) -> build_result<std::optional<std::string>> {
      if (path == "generic.slang")
        return std::optional{vertex + R"(
[shader("fragment")] float4 fs<let N:int, T : IFloat, let Flip:bool, let Bias:uint>(
    float2 uv:TEXCOORD0):SV_Target {
  return float4(uv, Flip ? 1 : N, Bias);
})"};
      return std::optional<std::string>{};
    };
    auto validators = tools;
    validators.revision = caors::sha256_digest{};
    auto session = build_session::open({{}, reader}, validators).value();
    std::string_view roots[] = {"generic.slang"};
    auto catalog = session.analyze(roots);
    require(catalog);
    auto shader = session.resolve(catalog.value(), {});
    require(shader);
    generic_argument args[] = {0, generic_type::float32, false, 1u};
    entry_specialization spec[] = {{stage::fragment, args}, {stage::fragment, args}};
    auto plan = [&](std::size_t count = 1) {
      return session.plan(shader.value(), {"default", {}, both, std::span(spec).first(count)});
    };
    check(plan(2).failed(), "重复特化");
    spec[0].execution = stage::compute;
    check(plan().failed(), "无关阶段");
    spec[0].execution = stage::fragment;
    auto base = plan();
    require(base);
    args[0] = 1;
    auto changed = plan();
    require(changed);
    check(base.value().key() == changed.value().key() &&
              base.value().fingerprint() != changed.value().fingerprint(),
          "特化指纹");
    program_cache cache(2);
    auto a = cache.compile(session, base.value());
    require(a);
    auto b = cache.compile(session, changed.value());
    require(b);
    for (std::size_t i = 0; i < 2; ++i)
      check(a.value().artifact->targets.at(i).entries.at(1).code !=
                b.value().artifact->targets.at(i).entries.at(1).code,
            "入口实参未生效");
    auto missing = session.compile(plan(0).value());
    check(missing.failed() && missing.error().detail.message.starts_with("fs "), "缺少泛型实参");
    args[0] = false;
    auto wrong = plan();
    check(wrong.value().fingerprint() != base.value().fingerprint() &&
              cache.compile(session, wrong.value()).failed(),
          "错误类型命中缓存");
    args[0] = 0;
    args[1] = 0;
    check(session.compile(plan().value()).failed(), "类型槽位接受整数");
    args[1] = generic_type::int32;
    check(session.compile(plan().value()).failed(), "类型约束失效");
    args[1] = static_cast<generic_type>(-1);
    check(plan().failed(), "未知类型实参");
  }
  const std::string with_constant = R"(
[SpecializationConstant] const int sample_count = 4;
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target {
  return float4(uv,float(sample_count),1);
})";
  for (const auto& profile : both) {
    auto single = build(vertex, with_constant, std::span(&profile, 1), tools);
    require(single);
    auto& entries = single.value().targets.front().entries;
    check(entries.front().constants.empty() && entries.back().constants.size() == 1 &&
              entries.back().constants.front().name == "sample_count" &&
              entries.back().constants.front().default_value == 4,
          "单目标特化项丢失");
  }
  auto unsupported = build(vertex, R"(
[SpecializationConstant] const float amount = 0.5;
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target {
  return float4(uv,amount,1);
})",
                           both, tools);
  check(unsupported.failed(), "未支持的特化类型被接受");
  auto separate = build(vertex, fragment, both, tools);
  require(separate);
  check(separate.value().dependencies.size() == 2, "跨模块依赖");
  auto mismatch = build(
      vertex,
      R"([shader("fragment")] float4 fs(float3 uv:TEXCOORD0):SV_Target{return float4(uv,1);})",
      both, tools);
  check(mismatch.failed() && mismatch.error().where == step::validate, "阶段类型不一致");
  auto flat = build(
      vertex,
      R"([shader("fragment")] float4 fs(nointerpolation float2 uv:TEXCOORD0):SV_Target{return float4(uv,0,1);})",
      both, tools);
  check(flat.failed() && flat.error().where == step::validate, "插值不匹配");
  auto bad_location = build(
      vertex,
      R"([shader("fragment")] float4 fs([[vk::location(2)]] float2 uv:TEXCOORD0):SV_Target{return float4(uv,0,1);})",
      both, tools);
  check(bad_location.failed() && bad_location.error().where == step::validate, "位置不匹配");
  const std::string uniform = R"(
struct Data {float4 color;};
[[vk::binding(0,0)]] ConstantBuffer<Data> params;
)";
  const std::string bound_vs =
      R"([shader("vertex")] float4 vs():SV_Position {return params.color;})";
  const std::string bound_fs =
      R"([shader("fragment")] float4 fs():SV_Target {return params.color;})";
  auto shared = build(uniform + bound_vs + bound_fs, "", both, tools);
  require(shared);
  check(shared.value().targets[0].entries[0].layout.resources.size() == 1 &&
            shared.value().targets[1].entries[1].layout.resources.size() == 1,
        "共享绑定");
  auto conflict = build(uniform + bound_vs, R"(
[[vk::binding(0,0)]] Texture2D<float4> image;
[shader("fragment")] float4 fs():SV_Target {return image.Load(int3(0,0,0));}
)",
                        both, tools);
  check(conflict.failed() && conflict.error().where == step::validate, "跨入口绑定类型冲突");
  const std::string other = R"(
struct Other { uint4 rgba; };
[[vk::binding(0,0)]] ConstantBuffer<Other> data;
[shader("fragment")] float4 fs():SV_Target {return float4(data.rgba);}
)";
  auto field_conflict = build(uniform + bound_vs, other, both, tools);
  auto web = build(uniform + bound_vs + bound_fs, "", {both, 1}, tools);
  require(web);
  check(web.value().targets.size() == 1 &&
            web.value().targets.front().profile.format == target::wgsl &&
            web.value().targets.front().digest == shared.value().targets[1].digest,
        "仅交付请求的 WGSL");
  auto web_conflict = build(uniform + bound_vs, other, {both, 1}, tools);
  check(web_conflict.failed() && web_conflict.error().where == step::validate,
        "WGSL 等长异型字段冲突");
  check(field_conflict.failed() && field_conflict.error().where == step::validate,
        "等长异型字段冲突");
  auto invalid_group = build(R"(
struct Data {float4 color;};
[[vk::binding(0,4)]] ConstantBuffer<Data> params;
)" + bound_vs + bound_fs,
                             "", both, tools);
  check(invalid_group.failed(), "超出组预算");
  auto uniforms = [](unsigned count) {
    std::string declarations = "struct Data {float4 value;};\n";
    std::string body = "[shader(\"fragment\")] float4 fs():SV_Target {return 0";
    for (unsigned i = 0; i < count; ++i) {
      auto name = "data" + std::to_string(i);
      declarations += "[[vk::binding(" + std::to_string(i) + "," + std::to_string(i % 4) +
                      ")]] ConstantBuffer<Data> " + name + ";\n";
      body += "+" + name + ".value";
    }
    return declarations + body + ";}";
  };
  const std::string plain_vs = R"([shader("vertex")] float4 vs():SV_Position {return 1;})";
  require(build(plain_vs + uniforms(12), "", both, tools));
  auto too_many = build(plain_vs + uniforms(13), "", both, tools);
  check(too_many.failed() && too_many.error().where == step::validate &&
            too_many.error().detail.message.find("Uniform") != std::string::npos,
        "阶段预算未阻止交付");
  auto wide = build(
      R"([shader("vertex")] float4 vs([[vk::location(16)]] float4 p:POSITION):SV_Position {return p;})" +
          uniforms(1),
      "", both, tools);
  check(wide.failed() && wide.error().where == step::validate &&
            wide.error().detail.message.find("16") != std::string::npos,
        "顶点位置超限");
  for (const auto& profile : both) {
    auto oversized =
        build(R"([shader("compute")][numthreads(16,16,1)] void cs(){})", "", {&profile, 1}, tools);
    check(oversized.failed() && oversized.error().where == step::validate &&
              oversized.error().detail.message.find("128") != std::string::npos,
          "计算工作组预算");
  }
  auto shared_memory = [](unsigned count) {
    return "groupshared uint store[" + std::to_string(count) + R"(];
[[vk::binding(0,0)]] RWStructuredBuffer<uint> dest;
[shader("compute")][numthreads(8,1,1)] void cs(uint i:SV_GroupIndex) {
  store[i] = i;
  GroupMemoryBarrierWithGroupSync();
  dest[i] = store[(i+1)%8];
})";
  };
  require(build(shared_memory(4096), "", both, tools));
  for (const auto& profile : both) {
    auto excess = build(shared_memory(4097), "", {&profile, 1}, tools);
    check(excess.failed() && excess.error().where == step::validate &&
              excess.error().detail.message.find("16384") != std::string::npos,
          "共享存储超限");
  }
  auto no_validator = build(vertex, fragment, {both + 1, 1}, {});
  check(no_validator.failed() && no_validator.error().where == step::validate, "缺失验证器");
  auto no_tint = tools;
  no_tint.tint.clear();
  auto partial = build(vertex, fragment, both, no_tint);
  check(partial.failed() && partial.error().where == step::validate, "第二目标失败");
  auto native = build(vertex, fragment, {both + 1, 1}, no_tint);
  require(native);
  check(native.value().targets.size() == 1 &&
            native.value().targets[0].digest == separate.value().targets[0].digest &&
            native.value().fingerprint != separate.value().fingerprint,
        "单目标输出");
  auto compute =
      build(R"([shader("compute")][numthreads(2,1,1)] void cs(){})", "", {both, 1}, tools);
  require(compute);
  check(compute.value().targets[0].entries[0].layout.workgroup[0] == 2, "WGSL 计算输出");
}
void pairings() {
  auto open = [](std::string source, unsigned revision) {
    source_snapshot snapshot{{},
                             [source = std::move(source)](std::string_view path)
                                 -> build_result<std::optional<std::string>> {
                               if (path == "root.slang")
                                 return std::optional{source};
                               return std::optional<std::string>{};
                             }};
    snapshot.revision[0] = static_cast<std::byte>(revision);
    auto session = build_session::open(std::move(snapshot));
    check(session.ok(), "打开配对会话");
    return std::move(session.value());
  };
  std::string_view roots[] = {"root.slang"};
  auto analyze = [&](build_session& session) {
    auto catalog = session.analyze(roots);
    if (catalog.failed())
      throw std::runtime_error(catalog.error().detail.message);
    return std::move(catalog.value());
  };
  const std::string vs = R"([shader("vertex")] float4 vs():SV_Position {return 0;}
)";
  const std::string fs = R"([shader("fragment")] float4 fs():SV_Target {return 1;}
)";
  auto first = open(vs + fs, 1);
  auto catalog = analyze(first);
  auto initial = first.resolve(catalog, {});
  check(initial.ok() && initial.value().programs().size() == 1 &&
            initial.value().programs()[0].key == "default" &&
            initial.value().rules().programs[0].scope == feature_scope::exact,
        "自动配对");
  auto saved = initial.value().programs();
  import_request restore{import_kind::reimport,
                         pairing_source::automatic,
                         {},
                         previous_import{initial.value().authority(), saved}};
  auto newer = open(vs + fs + R"([shader("fragment")] float4 other():SV_Target {return 2;})", 2);
  auto expanded = analyze(newer);
  check(newer.resolve(catalog, {}).failed(), "快照混用");
  check(newer.resolve(expanded, {}).failed(), "多片元歧义");
  auto restored = newer.resolve(expanded, restore);
  check(restored.ok() && restored.value().programs()[0] == saved[0] &&
            restored.value().revision() != initial.value().revision(),
        "新增入口不抢占");
  auto missing = open(vs, 3);
  auto depth = analyze(missing);
  check(missing.resolve(depth, restore).failed() && missing.resolve(depth, {}).failed(),
        "旧入口消失及隐式纯深度");
  check(first.resolve(catalog, {import_kind::reimport}).failed(), "缺失历史");
  auto edited = open(vs + R"([shader("fragment")] float4 fs():SV_Target {return 2;})", 5);
  auto same = edited.resolve(analyze(edited), restore);
  check(same.ok() && same.value().programs()[0] == saved[0], "函数体变化保留配对");
  auto changed_type = open(vs + R"([shader("fragment")] float2 fs():SV_Target {return 1;})", 6);
  auto conflict = changed_type.resolve(analyze(changed_type), restore);
  check(conflict.failed() && conflict.error().where == step::resolve &&
            conflict.error().detail.location == "default",
        "签名变化");
  auto compute = open(R"([shader("compute")][numthreads(1,1,1)] void cs(){})", 4);
  auto cs = compute.resolve(analyze(compute), {});
  check(cs.ok() && cs.value().programs()[0].entries[0].execution == stage::compute, "单计算入口");

  auto resolve_settings = [&] {
    auto vertex = saved[0].entries[0], fragment = saved[0].entries[1];
    auto added = std::ranges::find(expanded.entries(), "other", &entry_ref::function);
    check(added != expanded.entries().end(), "新增入口");
    std::string name = "material_feature_long_name", macro = "MATERIAL_FEATURE_LONG_MACRO";
    feature_encoding domain[] = {{1, 9}};
    feature_definition feature{
        {name, "f"}, caors::guid::from_bytes({1}), feature_source::material, macro, domain, 1};
    program_definition programs[] = {{{"lit", "l"}, {&feature.id, 1}, feature_scope::exact},
                                     {{"depth", "d"}, {}, feature_scope::exact}};
    symbol prop{"albedo", "a"}, state{"solid", "s"};
    pass_definition pass{{"forward", "p"}, state, {&prop, 1}, programs[0].id};
    definition rules{{&prop, 1}, {&feature, 1}, {&state, 1}, {&pass, 1}, programs};
    program_selection settings[] = {{"lit", {fragment, vertex}}, {"depth", {vertex}}};
    import_request request{import_kind::initial, pairing_source::settings, settings, {}, rules};
    settings[1].key = "lit";
    check(newer.resolve(expanded, request).failed(), "重复 Program 键");
    settings[1].key = "depth";
    settings[1].entries = {fragment};
    check(newer.resolve(expanded, request).failed(), "孤立片元");
    settings[1].entries = {vertex};
    auto result = newer.resolve(expanded, request);
    check(result.ok(), "显式共享顶点与纯深度");
    request.kind = import_kind::reimport;
    request.previous = previous_import{pairing_source::automatic, saved};
    check(newer.resolve(expanded, request).failed(), "来源切换");
    request.previous = previous_import{pairing_source::settings, result.value().programs()};
    std::ranges::reverse(settings[0].entries);
    auto repeated = newer.resolve(expanded, request);
    check(repeated.ok() && repeated.value().revision() == result.value().revision(),
          "配对顺序无关");
    settings[0].entries[1] = *added;
    check(newer.resolve(expanded, request).failed(), "同键换绑");
    settings[0].entries[1] = fragment;
    domain[0].macro_value = 10;
    auto changed = newer.resolve(expanded, request);
    check(changed.ok() && changed.value().revision() != result.value().revision(), "规则参与修订");
    programs[0].id.name = "other";
    request.rules.passes = {};
    check(newer.resolve(expanded, request).failed(), "孤立规则");
    return std::move(result.value());
  };
  auto shader = resolve_settings();
  newer = std::move(first);
  auto projected = project_variant(shader.rules(), {"lit", ""}, {});
  check(projected.ok() && projected.value().macros.size() == 1 &&
            projected.value().macros[0].value == 9 &&
            projected.value().macros[0].name == "MATERIAL_FEATURE_LONG_MACRO" &&
            shader.rules().passes[0].properties[0].name == "albedo",
        "规则与嵌套引用寿命");
}
void planning() {
  static_assert(!std::is_default_constructible_v<program_plan>);
  const std::string source = R"(
#ifndef DETAIL
#define DETAIL 0
#endif
[shader("vertex")] float4 vs():SV_Position {return 0;}
#if DETAIL != 2
[shader("fragment")] float4 fs():SV_Target {return DETAIL;}
#endif
)";
  auto open = [&](unsigned revision) {
    source_snapshot snapshot{
        {}, [text = source](std::string_view path) -> build_result<std::optional<std::string>> {
          if (path == "root.slang")
            return std::optional{text};
          return std::optional<std::string>{};
        }};
    snapshot.revision[0] = static_cast<std::byte>(revision);
    auto created = build_session::open(std::move(snapshot));
    check(created.ok(), "打开计划会话");
    return std::move(created.value());
  };
  constexpr auto guid = caors::guid::from_bytes({3});
  auto resolve = [&](build_session& session, bool conditional = false) {
    std::string_view roots[] = {"root.slang"};
    shader_macro macros[] = {{"DETAIL", 0}};
    analysis_case cases[] = {{"base", macros}};
    auto catalog = conditional ? session.analyze(roots, cases) : session.analyze(roots);
    if (catalog.failed())
      throw std::runtime_error(catalog.error().detail.message);
    auto entries = catalog.value().entries();
    auto vs = std::ranges::find(entries, stage::vertex, &entry_ref::execution);
    check(vs != entries.end(), "顶点入口");
    feature_encoding domain[] = {{0, 0}, {1, 1}, {2, 2}};
    feature_definition f{
        {"detail", "feature"}, guid, feature_source::material, "DETAIL", domain, 0};
    program_selection selected[] = {{"surface", {entries.begin(), entries.end()}},
                                    {"depth", {*vs}}};
    program_definition rules[] = {{{"surface", "lit"}, {&f.id, 1}, feature_scope::exact},
                                  {{"depth", "depth"}, {}, feature_scope::exact}};
    auto shader = session.resolve(catalog.value(), {import_kind::initial,
                                                    pairing_source::settings,
                                                    selected,
                                                    {},
                                                    {{}, {&f, 1}, {}, {}, rules}});
    if (shader.failed())
      throw std::runtime_error(shader.error().detail.message);
    return std::move(shader.value());
  };
  target_profile both[] = {{target::wgsl, "portable"}, {target::spirv, "portable"}};
  target_profile duplicate[] = {both[0], both[0]}, invalid[] = {{target::spirv, "unknown"}};
  feature_input detail[] = {{guid, feature_source::material, 1, "material"}};
  auto session = open(1);
  auto shader = resolve(session);
  auto initial = session.plan(shader, {"surface", detail, both});
  if (initial.failed())
    throw std::runtime_error(initial.error().detail.message);
  auto plan = std::move(initial.value());
  check(session.owns(plan) && plan.targets()[0].format == target::spirv &&
            plan.key().features.size() == 1 && plan.key().features[0].value == 1,
        "目标规范化与投影");
  std::ranges::reverse(both);
  auto reordered = session.plan(shader, {"surface", detail, both});
  check(reordered.ok() && reordered.value().fingerprint() == plan.fingerprint(), "目标顺序无关");
  feature_input zero[] = {{guid, feature_source::material, 0, "zero"}};
  auto defaulted = session.plan(shader, {"surface", {}, both});
  auto explicit_zero = session.plan(shader, {"surface", zero, both});
  check(defaulted.ok() && explicit_zero.ok() &&
            defaulted.value().fingerprint() == explicit_zero.value().fingerprint() &&
            defaulted.value().fingerprint() != plan.fingerprint(),
        "默认值、显式零与有效变化");
  auto single = session.plan(shader, {"surface", detail, {both, 1}});
  check(single.ok() && single.value().key() == plan.key() &&
            single.value().fingerprint() != plan.fingerprint(),
        "目标不影响逻辑键");
  check(session.plan(shader, {"surface", {}, duplicate}).failed() &&
            session.plan(shader, {"surface", {}, invalid}).failed() &&
            session.plan(shader, {"surface", {}, {}}).failed() &&
            session.plan(shader, {"missing", {}, both}).failed(),
        "非法计划");
  auto depth = session.plan(shader, {"depth", detail, both});
  auto empty = session.plan(shader, {"depth", {}, both});
  check(depth.ok() && empty.ok() && depth.value().key().features.empty() &&
            depth.value().fingerprint() == empty.value().fingerprint(),
        "未消费维度不影响指纹");
  auto conditional = resolve(session, true);
  check(session.plan(conditional, {"surface", {}, both}).ok() &&
            session.plan(conditional, {"surface", detail, both}).failed(),
        "条件宏冲突");
  detail[0].value = 2;
  auto missing = session.plan(shader, {"surface", detail, both});
  check(missing.failed() && missing.error().where == step::plan, "宏投影后入口消失");
  detail[0].value = 3;
  check(session.plan(shader, {"depth", detail, both}).failed(), "先检查完整输入再投影");
  detail[0].value = 1;
  auto moved = std::move(session);
  auto same = open(1);
  auto other = open(2);
  check(!session.owns(plan) && moved.owns(plan) && !same.owns(plan) &&
            other.plan(shader, {"surface", detail, both}).failed(),
        "会话身份与快照");
  auto updated = other.plan(resolve(other), {"surface", detail, both});
  check(updated.ok() && updated.value().fingerprint() != plan.fingerprint(), "快照变化");
  auto worker = std::async(std::launch::async, [&] {
    if (moved.owns(plan) || moved.plan(shader, {"surface", detail, both}).ok())
      return false;
    auto local = open(1);
    auto built = local.plan(resolve(local), {"surface", detail, both});
    return built.ok() && !local.owns(plan) && local.owns(built.value()) &&
           built.value().fingerprint() == plan.fingerprint();
  });
  check(worker.get(), "跨线程独立重建与身份隔离");
  auto replacement = same.plan(shader, {"surface", detail, both});
  check(replacement.ok(), "创建替代会话计划");
  moved = std::move(same);
  check(moved.owns(replacement.value()) && !same.owns(replacement.value()), "移动赋值转移计划身份");
  check(!moved.owns(plan) && plan.key().program == "surface" && plan.targets().size() == 2,
        "会话覆盖与计划寿命");
}
void discovery() {
  static_assert(!std::is_copy_constructible_v<build_session>);
  static_assert(!std::is_default_constructible_v<source_catalog>);
  check(build_session::open({}).failed(), "空读取器");
  std::string_view roots[] = {"demo.slang", "library.slang"};
  const shader_macro on[] = {{"VERT", 1}}, off[] = {{"VERT", 0}};
  const analysis_case cases[] = {{"vertex", on}, {"fragment", off}};
  int hits = 0;
  build_session* current = nullptr;
  bool blocked = false;
  auto reader = [&](std::string_view path) -> build_result<std::optional<std::string>> {
    if (path == "demo.slang") {
      blocked = current->analyze(roots).failed();
      return std::optional<std::string>{R"(
#include "shared.slangh"
#ifndef VERT
#define VERT 0
#endif
#if VERT
[shader("vertex")] float4 vs(uint index:SV_VertexID):SV_Position {return color();}
#else
[shader("fragment")] float4 fs():SV_Target {return color();}
#endif
)"};
    }
    if (path == "shared.slangh") {
      ++hits;
      return std::optional<std::string>{"float4 color(){ return 1; }"};
    }
    if (path == "library.slang")
      return std::optional<std::string>{"float4 plain():SV_Target {return 1;}"};
    if (path == "compute.slang")
      return std::optional<std::string>{R"([shader("compute")][numthreads(1,1,1)] void cs(){})"};
    if (path == "bad.slang")
      return std::optional<std::string>{"#include \"broken.slangh\"\n"};
    if (path == "broken.slangh")
      return caors::unexpected{build_error{step::read, {"", "不可读"}, {}}};
    return std::optional<std::string>{};
  };
  auto run = [&] {
    auto opened = build_session::open({{}, reader});
    check(opened.ok(), "打开会话");
    auto session = std::move(opened.value());
    current = &session;
    check(std::async(std::launch::async, [&] { return session.analyze(roots).failed(); }).get(),
          "跨线程拒绝");
    check(opened.value().analyze(roots).failed(), "移动后失效");
    auto found = session.analyze(roots, cases);
    if (found.failed())
      throw std::runtime_error(found.error().detail.message);
    check(blocked && hits == 1 && found.value().dependencies().size() == 3, "依赖快照");
    check(session.resolve(found.value(), {}).failed(), "互斥条件不得配对");
    auto repeated = session.analyze(roots, cases);
    check(repeated.ok() && repeated.value().revision() == found.value().revision(), "重复分析");
    auto single = session.analyze(roots);
    if (single.failed())
      throw std::runtime_error(single.error().detail.message);
    check(single.value().revision() != found.value().revision(), "条件摘要");
    std::string_view library[] = {"library.slang"};
    auto functions = session.analyze(library);
    check(functions.ok() && functions.value().entries().empty() &&
              std::ranges::any_of(functions.value().declarations(),
                                  [](const declaration& d) {
                                    return d.kind == declaration_kind::function &&
                                           d.name == "plain";
                                  }),
          "普通函数库声明");
    entry_request requested[] = {{"library.slang", "plain", stage::fragment}};
    const analysis_case manual[] = {{"manual", {}, requested}};
    auto explicit_result = session.analyze(library, manual);
    if (explicit_result.failed())
      throw std::runtime_error(explicit_result.error().detail.message);
    auto points = explicit_result.value().entries();
    check(points.size() == 1 && points[0].function == "plain" &&
              points[0].execution == stage::fragment,
          "未标注函数");
    requested[0].function = "missing";
    check(session.analyze(library, manual).failed(), "显式入口缺失");
    const analysis_case dup[] = {{"a", on}, {"a", off}};
    check(session.analyze(roots, dup).failed(), "重复条件");
    std::string_view invalid[] = {"../demo.slang"}, bad[] = {"bad.slang"},
                     compute[] = {"compute.slang"};
    check(session.analyze(invalid).failed() && session.analyze({}).failed(), "非法根模块");
    const shader_macro invalid_macros[] = {{"VERT", 1}, {"VERT", 0}};
    const analysis_case invalid_case[] = {{"invalid", invalid_macros}};
    auto rejected = session.analyze(roots, invalid_case);
    check(rejected.failed() && rejected.error().where == step::analyze &&
              rejected.error().condition == "invalid",
          "宏诊断");
    auto failure = session.analyze(bad, cases);
    check(failure.failed() && failure.error().where == step::read &&
              failure.error().detail.location == "broken.slangh" &&
              failure.error().condition == "vertex",
          "依赖读取诊断");
    auto cs = session.analyze(compute);
    check(cs.ok() && cs.value().entries().size() == 1 &&
              cs.value().entries()[0].execution == stage::compute,
          "失败后恢复");
    return std::move(found.value());
  };
  auto catalog = run();
  auto entries = catalog.entries();
  check(catalog.modules().size() == 2 && entries.size() == 2 && entries[0].module == "demo.slang" &&
            entries[0].execution == stage::vertex && entries[0].function == "vs" &&
            entries[0].condition == "vertex" && !entries[0].signature.empty() &&
            entries[1].execution == stage::fragment && entries[1].condition == "fragment",
        "条件入口及目录寿命");
}
std::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取测试输入 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}
auto read_words(const fs::path& path) {
  auto bytes = read(path);
  check(bytes.size() % 4 == 0, "未对齐的 SPIR-V");
  std::vector<std::uint32_t> words(bytes.size() / 4);
  std::memcpy(words.data(), bytes.data(), bytes.size());
  return words;
}
using granit_codegen::emit;
void compare(const fs::path& root) {
  std::ofstream out(root / "interfaces.h");
  out.exceptions(std::ios::badbit | std::ios::failbit);
  for (auto name : {"triangle",      "mesh",           "forward",      "pick_vertex",
                    "canvas_world",  "canvas_vertex",  "canvas_image", "canvas_solid",
                    "fullscreen",    "fxaa",           "encode_srgb",  "filmic",
                    "forward_blend", "shadowed_blend", "ibl_blend",    "shadow_ibl_blend",
                    "cast",          "sky_vertex",     "sky",          "ibl",
                    "shadow_ibl",    "shadowed",       "distant",      "sample",
                    "sample_moved",  "mask_color",     "mask_depth",   "mask_shadow",
                    "mask_probe",    "unlit",          "lit",          "custom",
                    "empty",         "strides",        "unsupported",  "dynamic",
                    "mixed"}) {
    auto native = read_words(root / (std::string(name) + ".spv"));
    auto web = read_words(root / (std::string(name) + ".rt.spv"));
    auto paired = reflect_portable_pair(native, web);
    if (std::string_view(name) == "unsupported") {
      auto b = reflect_portable(web);
      check(paired.failed() && b.failed() && paired.error().location == "main [0][0]" &&
                b.error().location == paired.error().location,
            "缺少 Storage 位置诊断");
      continue;
    }
    if (paired.failed())
      throw std::runtime_error(std::string(name) + " " + paired.error().location + ": " +
                               paired.error().message);
    auto& info = paired.value();
    if (std::string_view(name) == "mixed") {
      check(info.resources.size() == 3 && info.resources[0].group == 1 &&
                info.resources[0].name == "image" &&
                info.resources[0].kind == resource_kind::texture_2d &&
                info.resources[1].kind == resource_kind::sampler,
            "跨组纹理或采样器错误");
      auto& r = info.resources[2];
      check(r.group == 2 && r.binding == 3 && r.min_size == 80 && r.name == "surface" &&
                r.fields ==
                    std::vector<field_layout>{{0, 16, 1, 0, "tint", scalar_kind::float32, 4},
                                              {16, 4, 1, 0, "roughness", scalar_kind::float32, 1},
                                              {20, 4, 1, 0, "mode", scalar_kind::int32, 1},
                                              {24, 8, 1, 0, "flags", scalar_kind::uint32, 2},
                                              {32, 32, 2, 16, "layers", scalar_kind::float32, 4},
                                              {64, 4, 1, 0, "metallic", scalar_kind::float32, 1}},
            "混合材质字段布局错误");
      check(r.fields[1].alignment() == 4 && r.fields[3].alignment() == 8 &&
                r.fields[4].element_size() == 16 && r.fields[4].alignment() == 16,
            "元素对齐错误");
      continue;
    }
    if (std::string_view(name) != "strides")
      emit(out, name, info);
    check(info.entry == "main", "入口不匹配");
    // 下列固定用例独立核对绑定和字节范围，不依赖编译器生成的调试名称。
    for (auto& resource : info.resources) {
      resource.name.clear();
      resource.min_size = 0;
      for (auto& f : resource.fields)
        f = {f.offset, f.size, f.count, f.stride};
    }
    std::string_view id = name;
    if (id.ends_with("_blend"))
      id.remove_suffix(6);
    bool ibl = id == "ibl" || id == "shadow_ibl";
    bool shadow = id == "shadowed" || id == "shadow_ibl";
    bool lit = ibl || shadow || id == "lit" || id == "forward";
    if (id == "canvas_image") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::texture_2d, {}},
                                               {0, 1, resource_kind::sampler, {}}};
      check(info.target == stage::fragment && info.resources == expected, "画布采样布局不匹配");
    }
    if (id == "pick_vertex" || id == "canvas_world" || id == "canvas_vertex" ||
        id == "canvas_solid")
      check(info.resources.empty() &&
                info.target == (id != "canvas_solid" ? stage::vertex : stage::fragment),
            "画布接口不匹配");
    if (id == "filmic" || id == "fxaa" || id == "encode_srgb") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::texture_2d, {}},
                                               {0, 1, resource_kind::uniform, {{0, 16, 1, 16}}}};
      check(info.resources == expected && info.target == stage::fragment, "色调映射布局不匹配");
    }
    if (lit || id == "unlit" || id == "custom" || id == "sky") {
      std::vector<resource_layout> expected;
      if (id != "sky")
        expected.push_back(
            {0, 0, resource_kind::uniform, {{0, 16, 1, 0}, {16, 16, 1, 0}, {32, 16, 1, 0}}});
      if (lit)
        expected.push_back({0, 1, resource_kind::uniform, {{0, 1040, 65, 16}}});
      if (shadow) {
        expected.push_back({0, 2, resource_kind::uniform, {{0, 320, 20, 16}}});
        for (unsigned i = 3; i <= 6; ++i)
          expected.push_back({0, i, resource_kind::texture_2d, {}});
      }
      if (ibl || id == "sky") {
        expected.push_back({0, 7, resource_kind::uniform, {{0, 96, 6, 16}}});
        expected.push_back({0, 8, resource_kind::texture_2d, {}});
      }
      check(info.target == stage::fragment && info.resources == expected, "标准材质的布局不匹配");
      continue;
    }
    if (id.starts_with("mask_")) {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::uniform, {{0, 16, 1, 0}}}};
      if (id != "mask_probe") {
        expected[0].fields.push_back({16, 16, 1, 0});
        expected.push_back({0, 1, resource_kind::texture_2d, {}});
      }
      if (id == "mask_depth") {
        expected[0].binding = 2;
        expected[1].binding = 3;
      }
      check(info.target == stage::fragment && info.resources == expected, "裁剪接口不匹配");
      continue;
    }
    if (std::string_view(name) == "mesh" || std::string_view(name) == "triangle" ||
        std::string_view(name) == "distant")
      check(info.target == stage::vertex && info.resources.empty(), "顶点接口不匹配");
    if (std::string_view(name) == "empty")
      check(info.target == stage::compute && info.resources.empty() && info.workgroup[0] == 1 &&
                info.workgroup[1] == 1 && info.workgroup[2] == 1,
            "计算接口不匹配");
    if (std::string_view(name) == "strides") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::storage, {{0, 4, 0, 4}}},
                                               {0, 1, resource_kind::storage, {{0, 8, 0, 8}}}};
      check(info.resources == expected, "标量或二分量向量步长不匹配");
    }
    if (std::string_view(name) == "dynamic") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::storage, {{0, 16, 0, 16}}}};
      check(info.target == stage::compute && info.workgroup[0] == 8 && info.workgroup[1] == 1 &&
                info.workgroup[2] == 1 && info.resources == expected,
            "运行时数组接口不匹配");
    }
    if (id == "sample_moved") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::uniform, {{0, 16, 1, 16}}},
                                               {0, 3, resource_kind::texture_2d, {}},
                                               {0, 4, resource_kind::texture_2d, {}},
                                               {0, 5, resource_kind::sampler, {}}};
      check(info.target == stage::fragment && info.resources == expected, "迁移采样布局不匹配");
    }
    if (std::string_view(name) == "sample") {
      check(info.target == stage::fragment, "片元阶段不匹配");
      std::vector<resource_layout> expected = {{0, 0, resource_kind::uniform, {{0, 16, 1, 16}}},
                                               {0, 1, resource_kind::texture_2d, {}},
                                               {0, 2, resource_kind::sampler, {}}};
      check(info.resources == expected, "颜色、纹理或采样器不匹配");
    }
  }
  out.close();
  auto mismatch = reflect_portable_pair(read_words(root / "sample.spv"),
                                        read_words(root / "sample_moved.rt.spv"));
  check(mismatch.failed(), "未拒绝不同目标的绑定差异");
  auto wrong =
      reflect_portable_pair(read_words(root / "unlit.spv"), read_words(root / "mask_probe.rt.spv"));
  check(wrong.failed() && wrong.error().location == "main [0][0]", "同槽异长字段没有定位到绑定");
  auto wrong_stage =
      reflect_portable_pair(read_words(root / "triangle.spv"), read_words(root / "cast.rt.spv"));
  check(wrong_stage.failed(), "未拒绝异阶段入口");
}
void object_table_contract() {
  auto table = [](std::string_view type) {
    std::string source = "struct Object { " + std::string(type) + R"( data; };
[vk::binding(0, 3)] StructuredBuffer<Object> objects;
float4 main() : SV_Position { return float4(objects[0].data); }
)";
    auto result = compile_slang({"objects.slang", source, stage::vertex});
    if (result.failed())
      throw std::runtime_error(result.error().message);
    return reflect_portable(result.value().spirv);
  };
  auto valid = table("float4");
  check(valid.ok() && valid.value().resources.size() == 1 &&
            valid.value().resources[0].kind == resource_kind::read_only_storage &&
            valid.value().resources[0].min_size == 16 &&
            valid.value().resources[0].name == "objects",
        "顶点对象表反射错误");
  auto invalid = table("uint4");
  check(invalid.failed() && invalid.error().location == "main [3][0]", "误接收非浮点对象表");
}
void slang_contract() {
  const char* source = R"(
import palette;
struct Block { float4 value; };
[vk::binding(0, 2)] ConstantBuffer<Block> material;
[vk::binding(0, 1)] ConstantBuffer<Block> light;
float4 paint() : SV_Target0 { return shade(material.value * light.value); }
)";
  std::string module = "public float4 shade(float4 v) { return v; }";
  auto resolve = [&](std::string_view name) -> std::optional<std::string> {
    if (name == "palette.slang")
      return module;
    return {};
  };
  slang_cache cache(2);
  compile_input input{"shade.slang", source, stage::fragment, "paint"};
  auto result = cache.compile(input, resolve);
  if (result.failed())
    throw std::runtime_error(result.error().message);
  auto& shader = result.value().build->shader;
  check(shader.includes.size() == 1 && shader.includes.front().path == "palette.slang",
        "未跟踪 import");
  auto reflected = reflect_portable(shader.spirv);
  check(reflected.ok() && reflected.value().entry == "paint" &&
            reflected.value().resources.size() == 2 && reflected.value().resources[0].group == 1 &&
            reflected.value().resources[1].group == 2 &&
            shader.wgsl.find("fn paint(") != shader.wgsl.npos,
        "多组绑定或入口名不一致");
  check(cache.compile(input, resolve).value().reused, "未复用 import");
  module = "public float4 shade(float4 v) { return 1-v; }";
  auto changed = cache.compile(input, resolve).value();
  check(!changed.reused && changed.build->shader.wgsl != shader.wgsl &&
            changed.build->shader.spirv != shader.spirv,
        "import 变化未更新双目标");
  check(cache.compile(input).failed(), "缺失模块仍然成功");
  check(compile_slang({"../bad.slang", source, stage::fragment, "paint"}, resolve).failed(),
        "根路径越界");
}
void cache_contract() {
  slang_cache cache(2);
  std::string source = "#include \"parent.slangh\"\n[shader(\"fragment\")] float4 main() : "
                       "SV_Target0 { return shade(); }";
  std::string parent = "#include \"nested.slangh\"";
  std::optional<std::string> nested = "float4 shade() { return 1; }";
  unsigned calls = 0;
  auto read_file = [&](std::string_view name) -> std::optional<std::string> {
    ++calls;
    if (name == "parent.slangh")
      return parent;
    if (name == "nested.slangh")
      return nested;
    return {};
  };
  compile_input input{"a.slang", source, stage::fragment};
  auto build = [&] { return cache.compile(input, read_file); };
  auto first = build().value();
  check(!first.reused && first.build->shader.includes.size() == 2, "缺少嵌套依赖");
  const caors::sha256_digest tools{std::byte{1}};
  auto digest = first.build->input_digest(tools).value();
  check(digest != first.build->input_digest({std::byte{2}}).value(), "工具链变化未改变摘要");
  auto original = nested;
  nested.reset();
  check(build().failed(), "删除依赖后错误复用");
  nested = "invalid";
  check(build().failed(), "损坏依赖后错误复用");
  nested = original;
  check(build().value().build == first.build, "失败覆盖了旧制品");
  check(cache.compile(input).failed(), "未提供解析器时使用了旧依赖");
  auto broken =
      cache.compile(input, [](std::string_view) -> std::optional<std::string> { throw 1; });
  check(broken.failed() && broken.error().location == "parent.slangh", "解析异常缺少依赖位置");
  nested = "float4 shade() { return 0; }";
  calls = 0;
  auto changed = build().value();
  check(!changed.reused && calls == 2 && changed.build->shader.spirv != first.build->shader.spirv,
        "嵌套依赖变化未更新");
  check(changed.build->input_digest(tools).value() != digest, "依赖变化未改变摘要");
  parent = *nested;
  calls = 0;
  check(build().value().build->shader.includes.size() == 1 && calls == 1, "仍读取已移除的间接依赖");
  input.target = stage::compute;
  check(build().failed(), "不同阶段错误命中");
  input.target = stage::fragment;
  input.path = "b.slang";
  auto second = build().value();
  check(!second.reused, "不同路径错误命中");
  auto other = slang_cache(1).compile(input, read_file).value();
  check(second.build->input_digest(tools).value() == other.build->input_digest(tools).value(),
        "相同输入跨缓存摘要不同");
  input.path = "a.slang";
  check(build().value().reused, "第二个变体导致提前淘汰");
  input.path = "c.slang";
  check(!build().value().reused, "新路径错误命中");
  input.path = "b.slang";
  check(!build().value().reused && first.build->path == "a.slang", "淘汰顺序或快照寿命错误");
  slang_cache disabled(0);
  check(!disabled.compile(input, read_file).value().reused &&
            !disabled.compile(input, read_file).value().reused,
        "容量为零仍复用");
}
void definitions(const fs::path& root, const fs::path& output) {
  using enum feature_source;
  constexpr auto alpha = caors::guid::from_bytes({1});
  constexpr auto detail_id = caors::guid::from_bytes({2});
  feature_encoding mask[] = {{1, 7}, {0, 0}}, detail_values[] = {{0, 0}, {1, 1}};
  feature_definition features[] = {
      {{"Detail", "F2"}, detail_id, material, "LEAF_DETAIL", detail_values, 0},
      {{"AlphaTest", "F1"}, alpha, material, "LEAF_ALPHA", mask}};
  symbol properties[] = {{"tint", "P1"}}, states[] = {{"opaque", "S1"}};
  symbol both[] = {features[0].id, features[1].id};
  program_definition programs[] = {{{"color", "C"}, both, feature_scope::exact},
                                   {{"depth", "D"}, {both + 1, 1}, feature_scope::exact},
                                   {{"shadow", "S"}, {both + 1, 1}, feature_scope::conservative}};
  pass_definition passes[] = {{{"base", "pass"}, states[0], properties, programs[0].id}};
  definition desc{properties, features, states, passes, programs};
  feature_input values[] = {{detail_id, material, 0, "detail"}, {alpha, material, 0, "mode"}};
  auto project = [&](std::size_t index) {
    return project_variant(desc, programs[index].id, values);
  };
  slang_cache cache(8);
  unsigned reads = 0;
  auto source = read(root / "leaf.slang");
  auto include = read(root / "mask.slangh");
  auto resolve = [&](std::string_view name) -> std::optional<std::string> {
    if (name == "mask.slangh") {
      ++reads;
      return include;
    }
    return {};
  };
  std::vector<variant_key> seen;
  std::vector<std::uint32_t> previous_color;
  for (unsigned a : {0u, 1u}) {
    values[1].value = a;
    for (unsigned d : {0u, 1u}) {
      values[0].value = d;
      for (auto& program : programs) {
        auto result = project_variant(desc, program.id, values);
        check(result.ok(), "合法投影失败");
        auto& selection = result.value();
        auto& key = selection.key;
        bool color = program.id.name == "color";
        check(key.program == program.id.name && key.features.size() == (color ? 2u : 1u) &&
                  key.features[0] == feature_value{alpha, a} &&
                  (!color || key.features[1] == feature_value{detail_id, d}),
              "程序的逻辑投影错误");
        check(selection.macros.size() == key.features.size() &&
                  selection.macros[0] == shader_macro{"LEAF_ALPHA", a * 7} &&
                  (!color || selection.macros[1] == shader_macro{"LEAF_DETAIL", d}),
              "宏编码错误");
        auto artifact = cache.compile(
            {"leaf.slang", source, stage::fragment, program.id.name, selection.macros}, resolve);
        if (artifact.failed())
          throw std::runtime_error(artifact.error().message);
        bool repeated = std::ranges::find(seen, key) != seen.end();
        check(artifact.value().reused == repeated, "重复投影没有复用实际编译");
        if (repeated)
          continue;
        auto& compiled = artifact.value().build->shader;
        check(compiled.includes.size() == a, "条件依赖不匹配");
        if (color && d)
          check(previous_color != compiled.spirv, "Detail 未改变颜色程序");
        if (!output.empty()) {
          std::ofstream f(output / ("leaf_" + std::to_string(seen.size()) + ".spv"),
                          std::ios::binary);
          f.write(reinterpret_cast<const char*>(compiled.spirv.data()),
                  static_cast<std::streamsize>(compiled.spirv.size() * 4));
          f.close();
          check(f.good(), "写入变体失败");
          std::ofstream web(output / ("leaf_" + std::to_string(seen.size()) + ".wgsl"),
                            std::ios::binary);
          web << compiled.wgsl;
          web.close();
          check(web.good(), "写入 WGSL 变体失败");
        }
        seen.push_back(key);
        if (color)
          previous_color = compiled.spirv;
      }
    }
  }
  check(seen.size() == 8, "三个程序应有 4 + 2 + 2 个变体");
  auto rebuild = [&] {
    unsigned count = 0;
    for (unsigned a : {0u, 1u}) {
      values[1].value = a;
      for (unsigned d : {0u, 1u}) {
        values[0].value = d;
        for (auto& program : programs) {
          auto choice = project_variant(desc, program.id, values).value();
          std::ranges::reverse(choice.macros);
          reads = 0;
          auto built = cache.compile(
              {"leaf.slang", source, stage::fragment, program.id.name, choice.macros}, resolve);
          check(built.ok() && reads == a, "条件依赖漏读或重复读取");
          if (!built.value().reused)
            ++count;
        }
      }
    }
    return count;
  };
  check(rebuild() == 0, "重排宏或重复构建导致重编");
  include += "\n// 修改共享裁剪函数\n";
  check(rebuild() == 4, "共享依赖变化应只影响启用裁剪的四个变体");
  source += "\n// 主文件修订\n";
  check(rebuild() == 8 && rebuild() == 0, "主文件变更未完整失效");
  values[0].value = 0;
  auto baseline = project(0).value();
  auto defaults = project_variant(desc, programs[0].id, {values + 1, 1}).value();
  check(defaults.key == baseline.key && defaults.macros == baseline.macros, "默认值产生了额外变体");
  std::swap(values[0], values[1]);
  std::swap(features[0], features[1]);
  check(project(0).value().key == baseline.key, "重排改变逻辑键");
  std::swap(features[0], features[1]);
  std::swap(values[0], values[1]);
  mask[0].macro_value = 9;
  auto recoded = project(0).value();
  check(recoded.key == baseline.key && recoded.macros != baseline.macros, "编码与逻辑键混淆");
  mask[0].macro_value = 7;
  check(project_variant(desc, programs[1].id, {}).failed(), "缺少必填选择");
  check(project_variant(desc, {"missing", "unknown"}, values).failed(), "未知程序");
  values[0].source = geometry;
  check(project(1).failed() && project(1).error().location == "detail", "错误来源被投影丢弃");
  values[0].source = material;
  values[0].value = 3;
  check(project(1).failed(), "越界输入被投影丢弃");
  values[0] = values[1];
  check(project(0).failed(), "重复供值");
  values[0].guid = {};
  check(project(0).failed(), "未知维度");
  features[0].source = feature_source::unknown;
  check(validate_definition(desc).failed(), "未声明供值来源");
  features[0].source = material;
  detail_values[1].value = 0;
  check(validate_definition(desc).failed(), "同一逻辑值存在两种宏编码");
  detail_values[1].value = 1;
  features[0].default_value = 4;
  check(validate_definition(desc).failed(), "非法默认值");
  features[0].default_value = 0;
  features[0].guid = alpha;
  check(validate_definition(desc).failed(), "重复维度身份");
  features[0].guid = detail_id;
  features[0].macro = "LEAF_ALPHA";
  check(validate_definition(desc).failed(), "宏冲突");
  features[0].macro = "LEAF_DETAIL";
  programs[0].offline_features = {};
  auto empty = project_variant(desc, programs[0].id, {});
  check(empty.ok() && empty.value().key.features.empty() && empty.value().macros.empty(),
        "已确认不消费任何维度的程序仍要求供值");
  programs[0].offline_features = both;
  programs[0].scope = feature_scope::unknown;
  check(validate_definition(desc).failed(), "未确认的消费范围");
  programs[0].scope = feature_scope::exact;
  shader_macro macros[] = {{"TEST", 0}, {"TEST", 0}};
  compile_input invalid{"test.slang", "float4 main():SV_Target0{return 0;}", stage::fragment,
                        "main", macros};
  check(compile_slang(invalid).failed(), "重复宏");
  macros[1].name = "x -E other";
  check(compile_slang(invalid).failed(), "非法宏名");
  check(validate_definition(desc).ok(), "合法定义失败");
  symbol missing[] = {{"unknown", "line 8"}};
  auto reject = [&] {
    auto r = validate_definition(desc);
    check(r.failed() && r.error().location == "line 8", "错误引用缺失位置");
  };
  passes[0].properties = missing;
  reject();
  passes[0].properties = properties;
  programs[0].offline_features = missing;
  reject();
  programs[0].offline_features = both;
  passes[0].program = missing[0];
  reject();
  passes[0].program = programs[0].id;
  passes[0].state = missing[0];
  reject();
  passes[0].state = states[0];
  symbol duplicate[] = {properties[0], {"tint", "line 8"}};
  desc.properties = duplicate;
  reject();
}
}
int main(int argc, char** argv) try {
  if (argc == 5 && std::string_view(argv[1]) == "--reload") {
    reload_assets({argv[2], argv[3]}, argv[4]);
    return 0;
  }
  if (argc == 4 && std::string_view(argv[1]) == "--cache") {
    program_cache_contract({argv[2], argv[3]});
    return 0;
  }
  if (argc == 4 && std::string_view(argv[1]) == "--program") {
    artifacts({argv[2], argv[3]});
    return 0;
  }
  if (argc == 3 && std::string_view(argv[1]) == "--mesh") {
    fs::path root = argv[2];
    std::ofstream out(root / "mesh_entries.h");
    out.exceptions(std::ios::badbit | std::ios::failbit);
    for (std::string entry : {"meshVS", "shadeFS"}) {
      auto paired = reflect_portable_pair(read_words(root / (entry + ".spirv")),
                                          read_words(root / (entry + ".rt.spv")));
      if (paired.failed())
        throw std::runtime_error(paired.error().location + " " + paired.error().message);
      auto& info = paired.value();
      check(info.entry == entry && info.resources.size() == 2, "四组接口缺失");
      if (entry == "meshVS") {
        auto& objects = info.resources[1];
        check(objects.group == 3 && objects.binding == 0 && objects.min_size == 80 &&
                  objects.kind == resource_kind::read_only_storage && objects.fields.empty(),
              "只读对象表布局错误");
      }
      emit(out, entry, info, true);
    }
    out.close();
    return 0;
  }
  if (argc == 3 && std::string_view(argv[1]) == "--compare") {
    compare(argv[2]);
    return 0;
  }
  check(argc == 3 || argc == 4, "需要输入目录、标准着色器根目录，可追加输出目录");
  fs::path root = argv[1];
  object_table_contract();
  slang_contract();
  cache_contract();
  discovery();
  pairings();
  planning();
  definitions(root, argc == 4 ? fs::path(argv[3]) : fs::path{});
  check(compile_slang({"-help", "void main() {}", stage::compute}).failed(), "文件名被解释为选项");
  auto broken = compile_slang({"broken.slang", "float4 main( {", stage::vertex});
  check(broken.failed() && broken.error().message.find("broken.slang") != std::string::npos,
        "缺少源位置");
  auto source = read(root / "triangle.slang");
  auto missing = compile_slang({"triangle.slang", source, stage::vertex});
  check(missing.failed() && missing.error().message.find("color.slangh") != std::string::npos,
        "未报告缺失依赖");
  fs::path headers = argv[2];
  // 非标准样例保留单入口接口回归，覆盖不支持的物理布局等负例。
  std::size_t calls = 0;
  auto resolve = [&](std::string_view name) -> std::optional<std::string> {
    ++calls;
    if (name == "granit/standard/slang/surface.slangh" ||
        name == "granit/standard/slang/lighting.slangh" ||
        name == "granit/standard/slang/pbr.slangh")
      return read(headers / name);
    if (name == "granit/standard/slang/cast.slang")
      return read(headers / name);
    if (name != "color.slangh" && name != "mask.slangh")
      return {};
    return read(root / name);
  };
  for (auto [name, target] : {std::pair{"triangle", stage::vertex},
                              {"distant", stage::vertex},
                              {"sample", stage::fragment},
                              {"sample_moved", stage::fragment},
                              {"mask_color", stage::fragment},
                              {"mask_depth", stage::fragment},
                              {"mask_shadow", stage::fragment},
                              {"mask_probe", stage::fragment},
                              {"lit", stage::fragment},
                              {"custom", stage::fragment},
                              {"empty", stage::compute},
                              {"strides", stage::compute},
                              {"unsupported", stage::compute},
                              {"mixed", stage::fragment},
                              {"dynamic", stage::compute}}) {
    auto file = std::string(name) + ".slang";
    auto text = read(root / file);
    calls = 0;
    auto result = compile_slang({file, text, target}, resolve);
    if (result.failed())
      throw std::runtime_error(result.error().message);
    auto& output = result.value();
    const auto expected = file == "lit.slang" ? 3u
                          : file == "mask_shadow.slang"
                              ? 2u
                              : (file == "custom.slang" || file == "mask_color.slang" ||
                                         file == "mask_depth.slang" || target == stage::vertex
                                     ? 1u
                                     : 0u);
    check(output.includes.size() == expected && calls == expected, "依赖数量错误或重复查询");
    if (argc == 4) {
      std::ofstream f(fs::path(argv[3]) / (std::string(name) + ".spv"), std::ios::binary);
      f.write(reinterpret_cast<const char*>(output.spirv.data()),
              static_cast<std::streamsize>(output.spirv.size() * 4));
      f.close();
      check(f.good(), "写入失败");
      std::ofstream web(fs::path(argv[3]) / (std::string(name) + ".wgsl"), std::ios::binary);
      web << output.wgsl;
      web.close();
      check(web.good(), "写入 WGSL 失败");
    }
  }
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
