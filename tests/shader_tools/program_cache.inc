// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

void reload_assets(validation_tools tools, const fs::path& path) {
  const target_profile targets[] = {{shader_format::spirv, "portable"},
                                    {shader_format::wgsl, "portable"}};
  std::string_view roots[] = {"reload.slang"};
  caors::string dependency;
  tools.revision = caors::sha256_digest{};
  program_cache cache(2);
  auto build = [&] {
    auto reader = [&](std::string_view file) -> build_result<std::optional<caors::string>> {
      if (file == roots[0])
        return std::optional<caors::string>{R"(
#include "color.slangh"
struct Params {
  float4 tint;
  row_major float3x3 basis;
  column_major float4x4 transform;
  row_major float3x3 bones[2];
  column_major float4x4 frames[2];
};
[[vk::binding(0,0)]] ConstantBuffer<Params> params;
[SpecializationConstant] const int vertex_shift = -1;
[shader("vertex")] float4 vs(uint i:SV_VertexID):SV_Position {
  return float4(float2((i<<1)&2,i&2)*2.0+float(vertex_shift),0,1);
}
[SpecializationConstant] const int sample_count = 4;
[shader("fragment")] float4 fs<let Enabled:bool>():SV_Target {
  if (sample_count == 8) return float4(0,1,1,1);
  if (sample_count != 4) return float4(0,0,0,1);
  if (params.basis[1][2] != 2 || params.transform[2][1] != 3 ||
      params.bones[1][0][2] != 4 || params.frames[1][1][3] != 5) return float4(1,0,1,1);
  return Enabled ? shade(params.tint) : float4(0,1,0,1);
}
)"};
      if (file == "color.slangh")
        return std::optional{dependency};
      return std::optional<caors::string>{};
    };
    auto session = build_session::open({{}, reader}, tools).value();
    auto catalog = session.analyze(roots).value();
    auto shader = session.resolve(catalog, {}).value();
    generic_argument args[] = {true};
    entry_specialization stages[] = {{stage::fragment, args}};
    auto plan = session.plan(shader, {"default", {}, targets, stages}).value();
    auto result = cache.compile(session, plan);
    if (result.failed() && !tools.tint.empty())
      throw std::runtime_error((result.error().detail.message).c_str());
    return result;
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
    caors::string name = version == old.artifact ? "original" : "updated";
    for (auto& target : version->targets) {
      for (auto& entry : target.entries) {
        const bool vertex = entry.source.execution == stage::vertex;
        check(entry.constants.size() == 1 &&
                  entry.constants.front().name == (vertex ? "vertex_shift" : "sample_count") &&
                  entry.constants.front().default_value == (vertex ? -1 : 4),
              "特化项跨阶段泄漏或默认值错误");
        if (!vertex) {
          auto& layout = entry.paired_layout ? *entry.paired_layout : entry.layout;
          auto parameters = granit_tests::matrix_parameters(version != old.artifact);
          auto resolved =
              resolve_material_layout(target.profile.format, layout, {"base", parameters});
          check(resolved.ok(), "宿主材质布局解析失败");
          if (version == old.artifact)
            emit_bytes(
                out, target.profile.format == shader_format::spirv ? "native_layout" : "web_layout",
                resolved.value().pack().value());
          auto& fields = layout.resources.at(0).fields;
          using granit::gpu::matrix_major;
          check(fields.size() == 5 && fields[1].matrix.major == matrix_major::rows &&
                    fields[2].matrix.major == matrix_major::columns && fields[3].count == 2 &&
                    fields[3].matrix.stride == 16 && fields[3].stride == 48 &&
                    fields[4].stride == 64 && fields[4].matrix.major == matrix_major::columns,
                "矩阵主序或数组步长丢失");
          auto bad = entry;
          auto& wrong = bad.paired_layout ? *bad.paired_layout : bad.layout;
          wrong.resources[0].fields[3].matrix.stride = 12;
          check(encode_stage(bad).failed(), "不合法的 MatrixStride 被编码");
        }
        auto invalid_entry = entry;
        invalid_entry.constants.push_back(entry.constants.front());
        check(encode_stage(invalid_entry).failed(), "重复特化项被编码");
      }
    }
    // 不发布阶段别名，只能按泛型选择键消费程序。
    library_input input[] = {{"reload", *version}};
    shader_format formats[] = {shader_format::spirv, shader_format::wgsl};
    auto archive = build_library(input, formats).value();
    emit_bytes(out, name, encode_library(archive).value());
    emit_bytes(out, name + "_key", selection_key(*version).value());
  }
  out << "}\n";
}
void program_cache_contract(validation_tools tools) {
  const target_profile both[] = {{shader_format::wgsl, "portable"},
                                 {shader_format::spirv, "portable"}};
  const target_profile reversed[] = {both[1], both[0]};
  std::string_view roots[] = {"main.slang"};
  caors::string palette = "public float4 shade() { return 1; }";
  bool unreadable = false, missing = false, preferred = false;
  std::function<void()> callback;
  auto reader = [&](std::string_view path) -> build_result<std::optional<caors::string>> {
    if (callback)
      callback();
    if (path == roots[0])
      return std::optional<caors::string>{R"(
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
    return std::optional<caors::string>{};
  };
  auto take = [](auto result) {
    if (result.failed())
      throw std::runtime_error(
          (result.error().detail.location + " " + result.error().detail.message).c_str());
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
  auto revision = caors::sha256_digest{};
  revision[0] = std::byte{9};
  auto unrelated = take(build_session::open({revision, reader}, tools));
  auto next_plan = plan(unrelated, both);
  auto reused = take(cache.compile(unrelated, next_plan));
  check(reused.reused && reused.artifact == locked.artifact &&
            take(unrelated.compile(next_plan)).fingerprint == locked.artifact->fingerprint,
        "仅快照修订变化导致重编译或摘要漂移");
  check(std::ranges::any_of(
            locked.artifact->lookups,
            [](auto& lookup) { return lookup.path == "palette_color.slang" && !lookup.content; }),
        "缺少优先路径查询记录");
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
  auto recovered = take(cache.compile(worker, current));
  check(recovered.reused && recovered.artifact == locked.artifact,
        "依赖恢复后丢失此前已通过验证的快照");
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
  auto no_optimizer = tools;
  no_optimizer.spirv_opt = std::filesystem::absolute("missing-granit-spirv-opt");
  auto different = open(no_optimizer);
  check(cache.compile(different, plan(different, both)).failed(), "改变优化策略不应命中原缓存");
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
              before.entries[1].code() != after.entries[1].code(),
          "import 变更未更新片元代码或覆盖了旧快照");
  }
  program_cache disabled(0);
  auto fresh = open(tools);
  auto uncached = plan(fresh, both);
  check(!take(disabled.compile(fresh, uncached)).reused &&
            !take(disabled.compile(fresh, uncached)).reused,
        "零容量缓存");
  auto shader = take(fresh.resolve(take(fresh.analyze(roots)), {}));
  batch_request batch[] = {
      {{"default", {}, both}}, {{"bad", {}, both}}, {{"default", {}, reversed}}};
  check(disabled.compile_batch(fresh, shader, batch, {2}).failed(), "超限未拒绝");
  auto outputs = take(disabled.compile_batch(fresh, shader, batch));
  check(outputs.size() == 3 && outputs[0].status == batch_status::compiled && outputs[1].error &&
            outputs[1].status == batch_status::failed && outputs[2].request == 2 &&
            outputs[2].status == batch_status::duplicate &&
            outputs[0].artifact == outputs[2].artifact &&
            outputs[0].artifact->fingerprint == edited.artifact->fingerprint,
        "批量结果不一致");
  int seen = 0;
  auto filtered = take(cache.compile_batch(
      fresh, shader, batch,
      {3, [&](const auto&) { return ++seen == 1 ? batch_action::skip : batch_action::stop; }}));
  check(filtered[0].status == batch_status::skipped &&
            filtered[2].status == batch_status::cancelled,
        "筛选和取消");
  std::span<const feature_input> empty[] = {{}};
  batch[0].axes = empty;
  check(take(cache.compile_batch(fresh, shader, std::span(batch).first(1))).empty(), "空候选域");
}
