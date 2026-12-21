// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "artifact.h"
#include "../formats/shader/shader_access.h"
#include "input_hash.h"
#include <algorithm>
#include <caors/platform/config.h>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <spirv_reflect.h>
#if CAORS_PLATFORM_WINDOWS
#include <process.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace granit::shader_tools {
gpu::shader_code entry_artifact::code_view() const& noexcept {
  if (auto* words = std::get_if<std::vector<std::uint32_t>>(&code_); words && !words->empty())
    return gpu::detail::shader_access::validated_spirv(*words);
  if (auto* text = std::get_if<std::string>(&code_); text && !text->empty())
    return gpu::detail::shader_access::wgsl(*text);
  return {};
}
} // namespace granit::shader_tools

namespace granit::shader_tools::detail {
namespace {
namespace fs = std::filesystem;
// 直接传递参数，避免将宿主路径拼成 shell 命令。
bool run(std::vector<fs::path> args) {
  if (!args.front().is_absolute() ||
      args.front().native().find(fs::path::value_type{}) != fs::path::string_type::npos ||
      !fs::is_regular_file(args.front()))
    return false;
#if CAORS_PLATFORM_WINDOWS
  std::vector<std::wstring> quoted;
  for (auto& p : args)
    quoted.push_back(L"\"" + p.native() + L"\"");
  std::vector<const wchar_t*> argv;
  for (auto& arg : quoted)
    argv.push_back(arg.c_str());
  argv.push_back(nullptr);
  return _wspawnv(_P_WAIT, args.front().c_str(), argv.data()) == 0;
#else
  std::vector<char*> argv;
  for (auto& p : args)
    argv.push_back(const_cast<char*>(p.c_str()));
  argv.push_back(nullptr);
  pid_t pid;
  if (posix_spawn(&pid, args.front().c_str(), nullptr, nullptr, argv.data(), environ) != 0)
    return false;
  int status;
  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR)
      return false;
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}
struct workspace {
  fs::path path;
  ~workspace() {
    std::error_code ec;
    if (!path.empty())
      fs::remove_all(path, ec);
  }
};
auto fail(std::string location, std::string message) {
  return caors::unexpected{
      build_error{step::validate, {std::move(location), std::move(message)}, {}}};
}
struct varying {
  SpvReflectFormat format;
  uint32_t interpolation;
  unsigned sampling;
  bool operator==(const varying&) const = default;
};
using locations = std::map<uint32_t, varying>;
struct reflected {
  SpvReflectShaderModule module{};
  ~reflected() { spvReflectDestroyShaderModule(&module); }
};
// 只读已由 spirv-val 验证的单入口模块。SPIRV-Reflect 不提供工作组存储总量。
// 对普通 32 位类型按自然对齐排布，独立变量按 16 字节规划。只在实际使用时拒绝未知类型。
build_result<void> check_shared_storage(std::span<const uint32_t> words, const std::string& where) {
  struct shape {
    uint32_t size{}, alignment{};
  };
  constexpr uint32_t limit = 16384;
  auto aligned = [](uint32_t value, uint32_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
  };
  std::map<uint32_t, shape> types;
  std::map<uint32_t, uint32_t> constants;
  uint32_t total = 0;
  for (auto rest = words.subspan(5); !rest.empty();) {
    auto count = rest.front() >> 16;
    if (!count || count > rest.size())
      return fail(where, "工作组存储指令截断");
    auto op = rest.first(count);
    rest = rest.subspan(count);
    switch (op.front() & 0xffff) {
    case SpvOpCapability:
      if (op[1] == SpvCapabilityWorkgroupMemoryExplicitLayoutKHR)
        return fail(where, "portable 不支持显式工作组存储布局");
      break;
    case SpvOpTypeInt:
    case SpvOpTypeFloat:
      if (op[2] == 32)
        types[op[1]] = {4, 4};
      break;
    case SpvOpTypeVector:
      if (types[op[2]].size == 4 && op[3] >= 2 && op[3] <= 4)
        types[op[1]] = {4 * op[3], op[3] == 2 ? 8u : 16u};
      break;
    case SpvOpConstant:
      if (count == 4)
        constants[op[2]] = op[3];
      break;
    case SpvOpTypeMatrix:
    case SpvOpTypeArray: {
      auto element = types[op[2]];
      auto n = (op.front() & 0xffff) == SpvOpTypeArray ? constants[op[3]] : op[3];
      if (!element.size || !n)
        break;
      auto stride = aligned(element.size, element.alignment);
      types[op[1]] = {n > limit / stride ? limit + 1 : stride * n, element.alignment};
      break;
    }
    case SpvOpTypeStruct: {
      shape block{0, 1};
      for (auto member : op.subspan(2)) {
        auto field = types[member];
        if (!field.size) {
          block = {};
          break;
        }
        block.alignment = std::max(block.alignment, field.alignment);
        block.size = aligned(block.size, field.alignment) + field.size;
        if (block.size > limit)
          break;
      }
      if (block.size)
        types[op[1]] = {aligned(block.size, block.alignment), block.alignment};
      break;
    }
    case SpvOpTypePointer:
      if (op[2] == SpvStorageClassWorkgroup)
        types[op[1]] = types[op[3]];
      break;
    case SpvOpVariable:
      if (op[3] == SpvStorageClassWorkgroup) {
        auto size = types[op[1]].size;
        if (!size)
          return fail(where, "无法确定工作组共享存储的静态大小");
        total += aligned(size, 16);
        if (total > limit)
          return fail(where, "工作组共享存储超过 portable 上限 16384 字节");
      }
      break;
    default:
      break;
    }
  }
  return {};
}
bool inspect(std::span<const uint32_t> words, stage execution, locations& vars,
             const std::vector<specialization_constant>* native_constants, std::string& reason) {
  if (execution == stage::compute)
    return true;
  reflected owner;
  auto& module = owner.module;
  if (spvReflectCreateShaderModule(words.size_bytes(), words.data(), &module) !=
      SPV_REFLECT_RESULT_SUCCESS)
    return false;
  if (native_constants) {
    if (module.spec_constant_count != native_constants->size()) {
      reason = "SPIR-V 特化项数量与入口元数据不一致";
      return false;
    }
    for (unsigned j = 0; j < module.spec_constant_count; ++j) {
      auto& c = module.spec_constants[j];
      auto found =
          std::ranges::find(*native_constants, c.constant_id, &specialization_constant::id);
      auto* type = c.type_description;
      if (found == native_constants->end() || !type || type->op != SpvOpTypeInt ||
          type->traits.numeric.scalar.width != 32 || type->traits.numeric.scalar.signedness != 1 ||
          c.default_value_size != 4 || !c.default_value ||
          std::memcmp(c.default_value, &found->default_value, 4) != 0) {
        reason = "SPIR-V 特化项与声明类型、编号或默认值不一致";
        return false;
      }
    }
  }
  auto& e = module.entry_points[0];
  bool vertex = execution == stage::vertex;
  if (vertex) {
    unsigned occupied = 0;
    for (unsigned i = 0; i < e.input_variable_count; ++i) {
      auto& v = *e.input_variables[i];
      if (v.decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN)
        continue;
      if (v.location >= 16) {
        reason = "顶点输入位置 " + std::to_string(v.location) + " 超过 portable 上限 15";
        return false;
      }
      if ((occupied & (1u << v.location)) || v.member_count || v.array.dims_count ||
          v.numeric.matrix.column_count || (v.component != UINT32_MAX && v.component != 0) ||
          (v.format != SPV_REFLECT_FORMAT_R32_SFLOAT &&
           v.format != SPV_REFLECT_FORMAT_R32G32_SFLOAT &&
           v.format != SPV_REFLECT_FORMAT_R32G32B32_SFLOAT &&
           v.format != SPV_REFLECT_FORMAT_R32G32B32A32_SFLOAT))
        return false;
      occupied |= 1u << v.location;
    }
  }
  auto list = vertex ? e.output_variables : e.input_variables;
  auto count = vertex ? e.output_variable_count : e.input_variable_count;
  // SPIRV-Reflect 不暴露 centroid 和 sample。仅在验证过的单入口模块中读取直接修饰。
  std::map<uint32_t, unsigned> sampling;
  for (std::size_t offset = 5; offset < words.size();) {
    auto count = words[offset] >> 16;
    if (!count || count > words.size() - offset)
      return false;
    auto op = words[offset] & 0xffff;
    if (op == SpvOpGroupDecorate || op == SpvOpGroupMemberDecorate)
      return false;
    if (op == SpvOpDecorate && count >= 3) {
      auto decoration = words[offset + 2];
      if (decoration == SpvDecorationCentroid || decoration == SpvDecorationSample)
        sampling[words[offset + 1]] = decoration;
    }
    offset += count;
  }
  bool position = false;
  for (unsigned i = 0; i < count; ++i) {
    auto& v = *list[i];
    if (v.decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN) {
      if (v.built_in == SpvBuiltInPosition)
        position = true;
      continue;
    }
    if (v.format == SPV_REFLECT_FORMAT_UNDEFINED || v.array.dims_count || v.member_count ||
        v.numeric.matrix.column_count || v.numeric.scalar.width != 32 || v.location == UINT32_MAX ||
        (v.component != UINT32_MAX && v.component != 0))
      return false;
    uint32_t mode =
        v.decoration_flags & (SPV_REFLECT_DECORATION_FLAT | SPV_REFLECT_DECORATION_NOPERSPECTIVE);
    if (!vars.emplace(v.location, varying{v.format, mode, sampling[v.spirv_id]}).second)
      return false;
  }
  return !vertex || position;
}
bool compatible(const resource_layout& a, const resource_layout& b) {
  return a.kind == b.kind && a.min_size == b.min_size &&
         std::ranges::equal(a.fields, b.fields, [](auto& x, auto& y) {
           return x.offset == y.offset && x.size == y.size && x.count == y.count &&
                  x.stride == y.stride && x.scalar == y.scalar && x.lanes == y.lanes;
         });
}
bool write(const fs::path& path, std::span<const std::byte> data) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  out.close();
  return out.good();
}
}
build_result<void> validate_artifact(program_artifact& artifact, const validation_tools& tools,
                                     const caors::sha256_digest& plan, bool witness) try {
  workspace tmp;
  std::random_device random;
  auto dir = fs::temp_directory_path() /
             ("granit-" + std::to_string(random()) + "-" + std::to_string(random()));
  if (!fs::create_directory(dir))
    return fail(artifact.key.program, "无法创建验证目录");
  tmp.path = dir;
  input_hash digest;
  if (!digest.text("granit.artifact.v1") || !digest.hash.update(plan).ok())
    return fail({}, "制品摘要失败");
  locations native_outputs, native_inputs;
  for (auto& output : artifact.targets) {
    bool native = output.profile.format == gpu::shader_format::spirv;
    input_hash hash;
    if (!hash.text("granit.target.v2") ||
        !hash.number(static_cast<unsigned>(output.profile.format)) ||
        !hash.text(output.profile.profile) || !hash.number(output.entries.size()))
      return fail({}, "目标摘要失败");
    locations outputs, inputs;
    std::map<std::pair<uint32_t, uint32_t>,
             std::pair<const resource_layout*, const entry_artifact*>>
        slots;
    for (std::size_t i = 0; i < output.entries.size(); ++i) {
      auto& entry = output.entries[i];
      auto where = artifact.key.program + (native ? " SPIR-V " : " WGSL ") + entry.source.function;
      auto spv = dir / (std::to_string(i) + (native ? ".spv" : ".web.spv"));
      auto wgsl = dir / (std::to_string(i) + ".wgsl");
      std::vector<uint32_t> converted;
      std::span<const uint32_t> words;
      if (!hash.number(entry.constants.size()))
        return fail(where, "特化项摘要失败");
      std::set<std::uint32_t> ids;
      std::string_view prior_name;
      for (auto& c : entry.constants) {
        if (c.name <= prior_name || !ids.insert(c.id).second)
          return fail(where, "特化项名称或编号重复");
        prior_name = c.name;
        if (!hash.text(c.name) || !hash.number(c.id) ||
            !hash.number(static_cast<std::uint32_t>(c.default_value)))
          return fail(where, "特化项摘要失败");
      }
      if (!hash.stage(entry.source.execution))
        return fail(where, "阶段摘要失败");
      if (native) {
        words = std::get<std::vector<std::uint32_t>>(entry.code());
        if (!write(spv, std::as_bytes(words)) || !hash.number(words.size()) ||
            !hash.hash.update(std::as_bytes(words)).ok())
          return fail(where, "SPIR-V 写入或摘要失败");
      } else {
        auto& text = std::get<std::string>(entry.code());
        if (!write(wgsl, std::as_bytes(std::span(text))) || !hash.text(text))
          return fail(where, "WGSL 写入或摘要失败");
        if (!run({tools.tint, "-f", "spirv", "-o", spv, wgsl}))
          return fail(where, "Tint 不可用或 WGSL 验证失败");
      }
      if (!run({tools.spirv_val, "--target-env", "vulkan1.1", spv}))
        return fail(where, "spirv-val 不可用或验证失败");
      if (!native) {
        auto size = fs::file_size(spv);
        if (size < 20 || size % 4)
          return fail(where, "无效回译模块");
        converted.resize(size / 4);
        std::ifstream in(spv, std::ios::binary);
        if (!in.read(reinterpret_cast<char*>(converted.data()), static_cast<std::streamsize>(size)))
          return fail(where, "无法读取回译模块");
        words = converted;
      }
      auto layout = reflect_portable(words);
      if (layout.failed())
        return fail(where, layout.error().location + " " + layout.error().message);
      entry.layout = std::move(layout.value());
      entry.emitted_name = entry.layout.entry;
      auto budget = validate_portable_budget(entry.layout);
      if (budget.failed())
        return fail(where, budget.error().location + " " + budget.error().message);
      auto execution = entry.source.execution;
      if (execution == stage::compute) {
        auto shared = check_shared_storage(words, where);
        if (shared.failed())
          return shared;
      }
      std::string reason = "阶段、顶点位置或接口类型不支持";
      if (entry.layout.execution != execution ||
          !inspect(words, execution, execution == stage::vertex ? outputs : inputs,
                   native ? &entry.constants : nullptr, reason))
        return fail(where, std::move(reason));
      if (!native && artifact.targets.size() == 2) {
        // 编号属于目标，跨目标只比较声明名和默认语义。
        auto& source = artifact.targets.front().entries[i].constants;
        if (!std::ranges::equal(source, entry.constants, [](auto& a, auto& b) {
              return a.name == b.name && a.default_value == b.default_value;
            }))
          return fail(where, "双目标特化项声明或默认值不一致");
        auto pair = reflect_portable_pair(
            std::get<std::vector<std::uint32_t>>(artifact.targets.front().entries[i].code()),
            words);
        if (pair.failed())
          return fail(where, pair.error().location + " " + pair.error().message);
        entry.paired_layout = std::move(pair.value());
      }
      // 单入口资源已按组和绑定排序。即便同槽此前在另一个阶段出现也要拒绝本阶段重复。
      const resource_layout* prior = nullptr;
      for (auto& r : entry.layout.resources) {
        if (prior && prior->group == r.group && prior->binding == r.binding)
          return fail(where, "同阶段重复绑定");
        prior = &r;
        auto [it, added] = slots.try_emplace({r.group, r.binding}, &r, &entry);
        if (!added && !compatible(*it->second.first, r))
          return fail(where, "与 " + it->second.second->source.function + " 绑定冲突 [" +
                                 std::to_string(r.group) + "][" + std::to_string(r.binding) + "]");
      }
    }
    for (auto& [location, type] : inputs) {
      auto it = outputs.find(location);
      if (it == outputs.end() || it->second != type)
        return fail(output.entries.front().source.function + " / " +
                        output.entries.back().source.function,
                    "阶段接口不匹配 location " + std::to_string(location));
    }
    if (native) {
      native_outputs = std::move(outputs);
      native_inputs = std::move(inputs);
    } else if (artifact.targets.size() == 2 &&
               (native_inputs != inputs || native_outputs != outputs))
      return fail(artifact.key.program, "双目标阶段接口不一致");
    output.digest = hash.hash.digest();
    if (!(native && witness) && !digest.hash.update(output.digest).ok())
      return fail({}, "目标摘要失败");
  }
  if (witness)
    artifact.targets.erase(artifact.targets.begin());
  for (auto& dep : artifact.dependencies)
    if (!digest.text(dep.path) || !digest.text(dep.text))
      return fail({}, "依赖摘要失败");
  artifact.fingerprint = digest.hash.digest();
  return {};
} catch (const std::exception& e) {
  return fail(artifact.key.program, e.what());
}
} // namespace granit::shader_tools::detail
