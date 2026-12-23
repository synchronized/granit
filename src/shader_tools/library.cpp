// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../formats/shader/archive.h"
#include "../formats/shader/stage.h"
#include "../shared/reflected_entry.h"
#include <caors/containers/map.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/shader_tools/library.h>

namespace granit::shader_tools {
namespace {
namespace ar = granit::detail::archive;
namespace wire = ar::wire;
using ar::buffer;
using gpu::shader_format;
using wire::writer;
auto fail(std::string_view location, caors::string message) {
  return caors::unexpected{diagnostic{caors::string(location), std::move(message)}};
}
bool arguments(writer& out, const target_artifact& target) {
  bool used = false;
  for (const auto& entry : target.entries) {
    auto args = entry.arguments();
    used |= !args.empty();
    out.u32(wire::stages.encode(entry.source.execution));
    out.u32(static_cast<std::uint32_t>(args.size()));
    for (const auto& arg : args) {
      if (auto type = std::get_if<generic_type>(&arg)) {
        out.u32(1);
        out.u32(static_cast<std::uint32_t>(*type));
      } else if (auto i = std::get_if<std::int32_t>(&arg)) {
        out.u32(2);
        out.u32(static_cast<std::uint32_t>(*i));
      } else if (auto u = std::get_if<std::uint32_t>(&arg)) {
        out.u32(3);
        out.u32(*u);
      } else {
        out.u32(4);
        out.u32(std::get<bool>(arg) ? 1u : 0u);
      }
    }
  }
  return used;
}
}
caors::result<buffer, diagnostic> selection_key(const program_artifact& program) {
  auto& key = program.key;
  if (program.targets.empty() || program.targets.size() > wire::formats.values.size() ||
      key.features.size() > ar::max_key / 20)
    return fail(key.program, "目标或变体维度数量无效");
  writer out;
  out.u32(static_cast<std::uint32_t>(key.features.size()));
  caors::guid previous{};
  for (auto& f : key.features) {
    if (!(previous < f.guid))
      return fail(key.program, "Feature 必须按非空 GUID 严格递增");
    previous = f.guid;
    out.append(std::as_bytes(std::span(f.guid.bytes())));
    out.u32(f.value);
  }
  writer args;
  bool used = arguments(args, program.targets.front());
  std::array<bool, wire::formats.values.size()> seen{};
  for (const auto& target : program.targets) {
    auto id = wire::formats.encode(target.profile.format);
    if (!id || seen[id - 1])
      return fail(key.program, "未知或重复的制品目标");
    seen[id - 1] = true;
    if (target.entries.empty() || target.entries.size() > 2 || target.profile.profile != "portable")
      return fail(key.program, "需要完整的 portable 入口组合");
    if (&target != &program.targets.front()) {
      writer other;
      arguments(other, target);
      if (other.data != args.data)
        return fail(key.program, "阶段实参不一致");
    }
  }
  if (!used && key.features.empty())
    return buffer{};
  out.append(args.data);
  if (out.data.size() > ar::max_key)
    return fail(key.program, "选择键过长");
  return std::move(out.data);
}

caors::result<library_archive, diagnostic> build_library(std::span<const library_input> inputs,
                                                         std::span<const shader_format> targets) {
  if (inputs.empty() || targets.empty() || targets.size() > wire::formats.values.size() ||
      inputs.size() > ar::max_records / targets.size())
    return fail({}, "程序或目标数量无效");
  for (auto format : targets)
    if (!wire::formats.encode(format) || std::ranges::count(targets, format) != 1)
      return fail({}, "未知或重复的制品目标");
  caors::vector<buffer> keys;
  keys.reserve(inputs.size());
  caors::vector<ar::record> records;
  // 字节作为摘要相同时的次序和相等性依据。先记录临时编号，排序后再分配文件编号。
  caors::map<std::pair<caors::sha256_digest, buffer>, std::uint32_t> unique;
  for (auto& input : inputs) {
    auto& program = input.artifact;
    const auto& name = program.key.program;
    if (name.empty() || input.shader.empty() || !ar::text_ok(name) || !ar::text_ok(input.shader))
      return fail(name, "无效的 Shader 或 Program 名称");
    auto key = selection_key(program);
    if (key.failed())
      return caors::unexpected{key.error()};
    keys.push_back(std::move(key.value()));
    for (auto format : targets) {
      auto it = std::ranges::find_if(program.targets,
                                     [&](auto& t) { return t.profile.format == format; });
      if (it == program.targets.end())
        return fail(name, "缺少请求的目标制品");
      ar::record r{{input.shader, name, format, keys.back()}, {}};
      for (auto& entry : it->entries) {
        auto s = entry.source.execution;
        std::string_view alias;
        switch (s) {
        case stage::vertex:
          alias = input.vertex;
          break;
        case stage::fragment:
          alias = input.fragment;
          break;
        case stage::compute:
          alias = input.compute;
          break;
        default:
          return fail(name, "未知制品阶段");
        }
        if (!ar::text_ok(alias) || !ar::text_ok(entry.emitted_name) ||
            entry.code_view().format() != format)
          return fail(name, "阶段别名、入口或载荷格式无效");
        auto encoded = encode_stage(entry);
        if (encoded.failed())
          return caors::unexpected{encoded.error()};
        auto hash = caors::sha256(encoded.value());
        if (hash.failed())
          return fail(name, "阶段摘要失败");
        auto pos = unique
                       .try_emplace(std::pair{hash.value(), std::move(encoded.value())},
                                    static_cast<std::uint32_t>(unique.size()))
                       .first;
        r.stages.push_back({s, pos->second, alias, entry.emitted_name});
      }
      records.push_back(std::move(r));
    }
  }
  std::ranges::sort(records, [](const auto& a, const auto& b) { return ar::less(a.key, b.key); });
  writer out;
  out.u32(ar::directory_magic);
  out.u32(ar::version);
  out.u32(static_cast<std::uint32_t>(records.size()));
  out.u32(static_cast<std::uint32_t>(unique.size()));
  library_archive result;
  caors::vector<std::uint32_t> ids(unique.size());
  while (!unique.empty()) {
    auto node = unique.extract(unique.begin());
    auto& [hash, data] = node.key();
    ids[node.mapped()] = static_cast<std::uint32_t>(result.payloads.size());
    out.u64(data.size());
    out.append(hash);
    result.payloads.push_back(std::move(data));
  }
  for (auto& record : records) {
    auto& k = record.key;
    out.text(k.shader);
    out.text(k.program);
    out.u32(wire::formats.encode(k.format));
    out.blob(k.selection);
    out.u32(static_cast<std::uint32_t>(record.stages.size()));
    for (auto& s : record.stages) {
      out.u32(wire::stages.encode(s.stage));
      out.u32(ids[s.id]);
      out.text(s.alias);
      out.text(s.entry);
    }
    if (out.data.size() > ar::max_directory - 32)
      return fail(k.program, "目录超过容量");
  }
  auto hash = caors::sha256(out.data);
  if (hash.failed())
    return fail({}, "目录摘要失败");
  out.append(hash.value());
  result.directory = std::move(out.data);
  caors::vector<ar::record> checked;
  caors::vector<ar::bytes> views;
  if (!ar::parse(result.view(views), checked))
    return fail({}, "重复程序键、冲突别名或无效阶段组合");
  return result;
}

caors::result<buffer, diagnostic> encode_library(const library_archive& archive) {
  caors::vector<ar::record> records;
  caors::vector<ar::bytes> views;
  if (!ar::parse(archive.view(views), records))
    return fail({}, "无效着色器库");
  writer out;
  std::uint64_t offset =
      ar::header_size + archive.directory.size() + 8ull * archive.payloads.size();
  auto total = offset;
  for (auto& b : archive.payloads) {
    if (b.size() > out.data.max_size() - total)
      return fail({}, "文件超过容量");
    total += b.size();
  }
  out.data.reserve(static_cast<std::size_t>(total));
  out.u32(ar::magic);
  out.u32(ar::version);
  out.u64(total);
  out.u64(ar::header_size);
  out.u64(archive.directory.size());
  out.append(archive.directory);
  for (auto& b : archive.payloads) {
    out.u64(offset);
    offset += b.size();
  }
  for (auto& b : archive.payloads)
    out.append(b);
  return std::move(out.data);
}
caors::result<caors::vector<library_program_info>, diagnostic>
inspect_library(std::span<const std::byte> file) {
  gpu::shader_library_parts parts;
  caors::vector<ar::record> records;
  caors::vector<ar::bytes> views;
  caors::vector<caors::sha256_digest> digests;
  if (!ar::split(file, parts, views) || !ar::parse(parts, records, &digests))
    return fail({}, "着色器库格式或摘要错误，请重新构建");
  caors::vector<library_program_info> result;
  for (const auto& r : records) {
    const auto& k = r.key;
    library_program_info item{caors::string(k.shader),
                              caors::string(k.program),
                              k.format,
                              {k.selection.begin(), k.selection.end()},
                              {}};
    for (const auto& ref : r.stages) {
      item.stages.push_back(
          {ref.stage, caors::string(ref.alias), caors::string(ref.entry), ref.id, digests[ref.id]});
    }
    result.push_back(std::move(item));
  }
  return result;
}

struct library_reader::storage {
  buffer file;
  caors::vector<ar::record> records;
  caors::vector<ar::bytes> payloads;
  caors::vector<wire::stage_data> stages;
};

caors::result<library_reader, diagnostic> library_reader::load(ar::bytes file) {
  auto data = std::make_shared<storage>();
  data->file.assign(file.begin(), file.end());
  gpu::shader_library_parts parts;
  if (!ar::split(data->file, parts, data->payloads) || !ar::parse(parts, data->records))
    return fail({}, "着色器库格式或摘要错误，请重新构建");
  data->stages.reserve(data->payloads.size());
  for (auto payload : data->payloads) {
    auto decoded = wire::parse_stage(payload.first(payload.size() - wire::digest_size));
    if (!decoded || !gpu::detail::valid_entry(decoded->reflection()))
      return fail({}, "阶段正文或反射无效");
    data->stages.push_back(std::move(*decoded));
  }
  library_reader result;
  result.data_ = std::move(data);
  return result;
}

std::optional<library_stage_view> library_reader::find(gpu::shader_program_key key,
                                                       stage execution) const& noexcept {
  if (!data_)
    return std::nullopt;
  const auto& records = data_->records;
  auto it = std::ranges::lower_bound(records, key, ar::less, &ar::record::key);
  if (it == records.end() || ar::less(key, it->key))
    return std::nullopt;
  for (const auto& ref : it->stages) {
    if (ref.stage == execution) {
      const auto& item = data_->stages[ref.id];
      return library_stage_view{data_->payloads[ref.id], item.code, item.reflection()};
    }
  }
  return std::nullopt;
}
} // namespace granit::shader_tools
