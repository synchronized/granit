// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "artifact.h"
#include "input_hash.h"
#include "macro.h"
#include "targets/target.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/string.h>
#include <caors/containers/unordered_set.h>
#include <caors/containers/vector.h>
#include <cstring>
#include <granit/shader_tools/compiler.h>
#include <slang-com-ptr.h>
#include <slang.h>

namespace granit::shader_tools {
namespace {
using Slang::ComPtr;

struct activity_guard {
  bool& flag;
  explicit activity_guard(bool& value) : flag(value) { flag = true; }
  ~activity_guard() { flag = false; }
};

struct snapshot_reads {
  const source_snapshot& snapshot;
  const caors::string& condition;
  snapshot_reads(const source_snapshot& source, const caors::string& key)
      : snapshot(source), condition(key) {}
  // 记录缺失查询，避免不同根或宏条件在同一分析内看见相互矛盾的文件。
  caors::map<caors::string, std::optional<caors::string>, std::less<>> reads;
  caors::vector<caors::string> order;
  std::optional<build_error> failure;
  std::optional<caors::string> query(std::string_view path) {
    if (failure)
      return {};
    try {
      auto r = snapshot.read(path);
      if (r.failed()) {
        failure = std::move(r.error());
        failure->where = step::read;
        failure->condition = condition;
        if (failure->detail.location.empty())
          failure->detail.location = path;
      } else if (r.value() && r.value()->find('\0') != caors::string::npos) {
        failure = build_error{step::read, {caors::string(path), "源码含空字符"}, condition};
      } else
        return std::move(r.value());
    } catch (...) {
      failure = build_error{step::read, {caors::string(path), "快照读取异常"}, condition};
    }
    return {};
  }
  std::optional<caors::string> operator()(std::string_view path) {
    if (failure)
      return {};
    auto [it, inserted] = reads.try_emplace(caors::string(path));
    if (inserted) {
      order.push_back(it->first);
      it->second = query(path);
    }
    return it->second;
  }
};
bool logical(std::string_view path) {
  return !path.empty() && path.front() != '/' && path.front() != '-' && path.front() != '@' &&
         path.find_first_of(":\\") == path.npos && path.find('\0') == path.npos && path != ".." &&
         !path.starts_with("../") && !path.ends_with("/..") && path.find("/../") == path.npos;
}

// 会话及其所有编译对象都在本次调用内释放，文件系统借用至会话销毁。
struct sources final : ISlangFileSystem {
  const include_resolver& resolve;
  caors::vector<dependency> files;
  bool failed{};
  explicit sources(const include_resolver& r) : resolve(r) {}
  uint32_t SLANG_MCALL addRef() noexcept override { return 1; }
  uint32_t SLANG_MCALL release() noexcept override { return 1; }
  void* SLANG_MCALL castAs(const SlangUUID& id) noexcept override {
    if (id == ISlangUnknown::getTypeGuid() || id == ISlangCastable::getTypeGuid() ||
        id == ISlangFileSystem::getTypeGuid())
      return static_cast<ISlangFileSystem*>(this);
    return nullptr;
  }
  SlangResult SLANG_MCALL queryInterface(const SlangUUID& id, void** out) noexcept override {
    *out = castAs(id);
    return *out ? SLANG_OK : SLANG_E_NO_INTERFACE;
  }
  SlangResult SLANG_MCALL loadFile(const char* path, ISlangBlob** out) noexcept override {
    *out = nullptr;
    try {
      caors::string name(path);
      std::ranges::replace(name, '\\', '/');
      while (name.starts_with("./"))
        name.erase(0, 2);
      // import 只接受受控源码，不探测或加载宿主的预编译模块。
      if (!logical(name) || name.ends_with(".slang-module") || !resolve)
        return SLANG_E_NOT_FOUND;
      auto it = std::ranges::find(files, name, &dependency::path);
      if (it == files.end()) {
        auto text = resolve(name);
        if (!text)
          return SLANG_E_NOT_FOUND;
        files.push_back({std::move(name), std::move(*text)});
        it = files.end() - 1;
      }
      *out = slang_createBlob(it->text.data(), it->text.size());
      return *out ? SLANG_OK : SLANG_FAIL;
    } catch (...) {
      failed = true;
      return SLANG_FAIL;
    }
  }
};
caors::string text(ISlangBlob* blob) {
  if (!blob || !blob->getBufferSize())
    return {};
  return {static_cast<const char*>(blob->getBufferPointer()), blob->getBufferSize()};
}
SlangStage native_stage(stage execution) {
  switch (execution) {
  case stage::vertex:
    return SLANG_STAGE_VERTEX;
  case stage::fragment:
    return SLANG_STAGE_FRAGMENT;
  case stage::compute:
    return SLANG_STAGE_COMPUTE;
  }
  return SLANG_STAGE_NONE;
}
struct module_input {
  std::string_view path, source;
  std::span<const shader_macro> macros;
};
thread_local ComPtr<slang::IGlobalSession> global;
// 分析和代码生成共用受控文件系统、目标配置与宏验证。
template <class T, class Action>
caors::result<T, diagnostic> with_module(module_input input, const include_resolver& resolve,
                                         Action action) {
  auto fail = [&](caors::string message) {
    return caors::unexpected{diagnostic{caors::string(input.path), std::move(message)}};
  };
  caors::unordered_set<std::string_view> seen;
  caors::vector<caors::string> values;
  caors::vector<slang::PreprocessorMacroDesc> macros;
  values.reserve(input.macros.size());
  for (auto& macro : input.macros) {
    if (!detail::valid_macro(macro.name) || !seen.insert(macro.name).second)
      return fail("无效或重复的宏名称 " + macro.name);
    macros.push_back({macro.name.c_str(),
                      values.emplace_back(caors::string(std::to_string(macro.value))).c_str()});
  }

  // 仅复用线程内的编译器基础状态。独立会话隔离宏、导入和失败结果。
  if (!global && SLANG_FAILED(slang::createGlobalSession(global.writeRef())))
    return fail("无法创建 Slang 编译器");
  sources files(resolve);
  std::array<slang::TargetDesc, detail::targets.size()> targets{};
  for (std::size_t i = 0; i < targets.size(); ++i) {
    auto& target = *detail::targets[i];
    targets[i].format = target.slang_format;
    if (target.profile)
      targets[i].profile = global->findProfile(target.profile);
  }
  using option = slang::CompilerOptionName;
  using kind = slang::CompilerOptionValueKind;
  slang::CompilerOptionEntry options[] = {{option::VulkanUseEntryPointName, {kind::Int, 1}},
                                          {option::WarningsAsErrors, {kind::String, 0, 0, "all"}}};
  slang::SessionDesc config;
  config.fileSystem = &files;
  config.targets = targets.data();
  config.targetCount = std::size(targets);
  config.compilerOptionEntries = options;
  config.compilerOptionEntryCount = std::size(options);
  config.preprocessorMacros = macros.data();
  config.preprocessorMacroCount = static_cast<SlangInt>(macros.size());
  ComPtr<slang::ISession> session;
  if (SLANG_FAILED(global->createSession(config, session.writeRef())))
    return fail("无法创建 Slang 会话");
  ComPtr<slang::IBlob> log;
  auto error = [&] {
    auto message = text(log);
    return fail(message.empty() ? "Slang 编译失败" : std::move(message));
  };
  caors::string path(input.path), source(input.source);
  auto* module = session->loadModuleFromSourceString("granit_input", path.c_str(), source.c_str(),
                                                     log.writeRef());
  if (!module || files.failed)
    return error();
  return action(module, session.get(), log, files, error);
}
}
caors::result<compiled_shader, diagnostic> compile_slang(compile_input input,
                                                         const include_resolver& resolve) {
  auto fail = [&](caors::string message) {
    return caors::unexpected{diagnostic{caors::string(input.path), std::move(message)}};
  };
  if (!logical(input.path) || !detail::valid_macro(input.entry) || input.source.empty() ||
      input.source.find('\0') != input.source.npos)
    return fail("无效 Slang 输入或入口");
  auto stage_id = native_stage(input.execution);
  if (stage_id == SLANG_STAGE_NONE)
    return fail("未知阶段");
  return with_module<compiled_shader>(
      {input.path, input.source, input.macros}, resolve,
      [&](slang::IModule* module, slang::ISession* session, ComPtr<slang::IBlob>& log,
          sources& files, auto error) -> caors::result<compiled_shader, diagnostic> {
        caors::string entry(input.entry);
        ComPtr<slang::IEntryPoint> point;
        if (SLANG_FAILED(module->findAndCheckEntryPoint(entry.c_str(), stage_id, point.writeRef(),
                                                        log.writeRef())))
          return error();
        slang::IComponentType* parts[] = {module, point};
        ComPtr<slang::IComponentType> program, linked;
        if (SLANG_FAILED(session->createCompositeComponentType(parts, 2, program.writeRef(),
                                                               log.writeRef())) ||
            SLANG_FAILED(program->link(linked.writeRef(), log.writeRef())))
          return error();
        // 此便捷入口固定交付一对 SPIR-V 和 WGSL。
        const auto spirv_slot = detail::target_slot(detail::spirv_target);
        const auto wgsl_slot = detail::target_slot(detail::wgsl_target);
        for (auto index : {spirv_slot, wgsl_slot}) {
          auto* layout = linked->getLayout(index, log.writeRef());
          if (!layout || layout->getEntryPointCount() != 1)
            return error();
          if (layout->getEntryPointByIndex(0)->getStage() != stage_id)
            return fail("入口声明阶段与请求不一致");
        }
        ComPtr<slang::IBlob> binary, web;
        if (SLANG_FAILED(
                linked->getEntryPointCode(0, spirv_slot, binary.writeRef(), log.writeRef())) ||
            SLANG_FAILED(linked->getEntryPointCode(0, wgsl_slot, web.writeRef(), log.writeRef())) ||
            files.failed)
          return error();
        compiled_shader output;
        entry_artifact::payload payload;
        if (!binary || !web || !detail::spirv_target.extract(*binary.get(), payload))
          return fail("双目标输出无效");
        output.spirv = std::get<caors::vector<std::uint32_t>>(std::move(payload));
        if (!detail::wgsl_target.extract(*web.get(), payload))
          return fail("双目标输出无效");
        output.wgsl = std::get<caors::string>(std::move(payload));
        output.includes = std::move(files.files);
        return output;
      });
}

namespace {
// 类型和值参数的分组反射会丢失混排顺序，沿声明树读取实际槽位。
std::optional<caors::string> argument_text(slang::DeclReflection* slot,
                                           const generic_argument& arg) {
  auto* value = slot->asVariable();
  if (!value) {
    constexpr const char* names[] = {"float", "float2", "float3", "float4", "int", "uint"};
    if (auto* type = std::get_if<generic_type>(&arg))
      return names[static_cast<unsigned>(*type)];
    return {};
  }
  using scalar = slang::TypeReflection;
  auto* type = value->getType();
  if (!type || type->getKind() != scalar::Kind::Scalar)
    return {};
  switch (type->getScalarType()) {
  case scalar::Int32:
    if (auto* v = std::get_if<std::int32_t>(&arg))
      return caors::string(std::to_string(*v));
    break;
  case scalar::UInt32:
    if (auto* v = std::get_if<std::uint32_t>(&arg))
      return caors::string(std::to_string(*v)) + "u";
    break;
  case scalar::Bool:
    if (auto* v = std::get_if<bool>(&arg))
      return *v ? "true" : "false";
    break;
  default:
    break;
  }
  return {};
}

caors::string signature(slang::FunctionReflection* fn) {
  caors::string result;
  auto append = [&](slang::TypeReflection* type) {
    ComPtr<slang::IBlob> name;
    if (!type || SLANG_FAILED(type->getFullName(name.writeRef())) || !name)
      return false;
    result += text(name);
    return true;
  };
  if (!append(fn->getReturnType()))
    return {};
  result += "(";
  for (unsigned i = 0; i < fn->getParameterCount(); ++i) {
    if (i)
      result += ",";
    if (!append(fn->getParameterByIndex(i)->getType()))
      return {};
  }
  return result + ")";
}
std::optional<declaration_kind> classify(slang::DeclReflection::Kind kind) {
  using k = slang::DeclReflection::Kind;
  switch (kind) {
  case k::Func:
    return declaration_kind::function;
  case k::Struct:
  case k::Enum:
    return declaration_kind::type;
  case k::Variable:
    return declaration_kind::variable;
  case k::Generic:
    return declaration_kind::generic;
  case k::Namespace:
    return declaration_kind::namespace_;
  default:
    return {};
  }
}
caors::result<void, diagnostic> discover(module_input input, const include_resolver& resolve,
                                         const analysis_case& item,
                                         caors::vector<declaration>& declarations,
                                         caors::vector<entry_ref>& entries) {
  return with_module<void>(
      input, resolve,
      [&](slang::IModule* module, slang::ISession*, ComPtr<slang::IBlob>& log, sources& files,
          auto error) -> caors::result<void, diagnostic> {
        auto* reflected = module->getModuleReflection();
        if (!reflected)
          return error();
        for (unsigned i = 0; i < reflected->getChildrenCount(); ++i) {
          auto* child = reflected->getChild(i);
          if (!child)
            return error();
          auto kind = classify(child->getKind());
          if (kind && child->getName())
            declarations.push_back(
                {*kind, caors::string(input.path), child->getName(), caors::string(item.key)});
        }
        auto record = [&](slang::IEntryPoint* point,
                          const entry_request* request) -> caors::result<void, diagnostic> {
          auto* fn = point->getFunctionReflection();
          auto* layout =
              point->getLayout(detail::target_slot(detail::spirv_target), log.writeRef());
          if (!fn || !fn->getName() || !layout || layout->getEntryPointCount() != 1)
            return error();
          stage execution;
          switch (layout->getEntryPointByIndex(0)->getStage()) {
          case SLANG_STAGE_VERTEX:
            execution = stage::vertex;
            break;
          case SLANG_STAGE_FRAGMENT:
            execution = stage::fragment;
            break;
          case SLANG_STAGE_COMPUTE:
            execution = stage::compute;
            break;
          default:
            return caors::unexpected{diagnostic{caors::string(input.path), "不支持的入口阶段"}};
          }
          auto types = signature(fn);
          if (types.empty())
            return caors::unexpected{diagnostic{caors::string(input.path), "无法读取入口签名"}};
          entry_ref entry{caors::string(input.path), fn->getName(), std::move(types),
                          caors::string(item.key), execution};
          if (request && (execution != request->execution || entry.function != request->function))
            return caors::unexpected{diagnostic{entry.module, "显式入口与实际阶段或函数不符"}};
          if (std::ranges::find(entries, entry) == entries.end())
            entries.push_back(std::move(entry));
          return {};
        };
        const auto count = module->getDefinedEntryPointCount();
        for (SlangInt32 i = 0; i < count; ++i) {
          ComPtr<slang::IEntryPoint> point;
          if (SLANG_FAILED(module->getDefinedEntryPoint(i, point.writeRef())) || !point)
            return error();
          if (auto r = record(point.get(), nullptr); r.failed())
            return r;
        }
        for (const auto& request : item.explicit_entries) {
          if (request.module != input.path)
            continue;
          ComPtr<slang::IEntryPoint> point;
          caors::string name(request.function);
          if (SLANG_FAILED(module->findAndCheckEntryPoint(name.c_str(),
                                                          native_stage(request.execution),
                                                          point.writeRef(), log.writeRef())) ||
              !point)
            return error();
          if (auto r = record(point.get(), &request); r.failed())
            return r;
        }
        if (files.failed)
          return error();
        return {};
      });
}
}

build_result<build_session> build_session::open(source_snapshot snapshot, validation_tools tools) {
  if (!snapshot.read)
    return caors::unexpected{build_error{step::read, {"", "缺少快照读取器"}, {}}};
  if (!tools.spirv_opt.empty() && !tools.spirv_opt.is_absolute())
    return caors::unexpected{build_error{step::validate, {"", "spirv-opt 需要绝对路径"}, {}}};
  build_session session(std::move(snapshot));
  session.tools_ = std::move(tools);
  return session;
}

build_result<source_catalog> build_session::analyze(std::span<const std::string_view> roots,
                                                    std::span<const analysis_case> cases) {
  caors::string condition;
  auto fail = [&](std::string_view path, caors::string message) {
    return caors::unexpected{
        build_error{step::analyze, {caors::string(path), std::move(message)}, condition}};
  };
  if (!snapshot_ || thread_ != std::this_thread::get_id() || active_)
    return fail({}, "会话失效、跨线程或重入");
  activity_guard busy(active_);
  if (roots.empty())
    return fail({}, "缺少根模块");
  source_catalog result;
  result.snapshot_revision_ = snapshot_->revision;
  caors::unordered_set<std::string_view> unique;
  for (auto root : roots) {
    if (!logical(root) || root.starts_with("./") || root.ends_with('/') || root == "." ||
        root.ends_with("/.") || root.find("/./") != root.npos || root.find("//") != root.npos ||
        root.ends_with(".slang-module") || !unique.insert(root).second)
      return fail(root, "无效或重复的根模块");
    result.modules_.emplace_back(root);
  }
  unique.clear();
  for (auto& item : cases)
    if (item.key.empty() || item.key.find('\0') != item.key.npos || !unique.insert(item.key).second)
      return fail(item.key, "无效或重复的条件键");
  const analysis_case implicit[] = {{{}, {}}};
  if (cases.empty())
    cases = implicit;

  snapshot_reads batch{*snapshot_, condition};
  include_resolver read = std::ref(batch);
  auto& failure = batch.failure;
  auto& reads = batch.reads;
  detail::input_hash digest;
  auto bad_hash = fail({}, "无法计算分析摘要");
  if (!digest.text("granit.catalog.v1") || !digest.hash.update(snapshot_->revision).ok() ||
      !digest.number(roots.size()))
    return bad_hash;
  for (auto root : roots)
    if (!digest.text(root))
      return bad_hash;
  if (!digest.number(cases.size()))
    return bad_hash;
  for (auto& item : cases) {
    condition = item.key;
    auto& retained = result.conditions_.emplace_back();
    retained.key = condition;
    retained.macros.assign(item.macros.begin(), item.macros.end());
    if (!digest.text(item.key) || !digest.number(item.macros.size()))
      return bad_hash;
    for (auto& m : item.macros)
      if (!digest.text(m.name) || !digest.number(m.value))
        return bad_hash;
    if (!digest.number(item.explicit_entries.size()))
      return bad_hash;
    for (const auto& e : item.explicit_entries) {
      if (std::ranges::find(roots, e.module) == roots.end() || !detail::valid_macro(e.function) ||
          native_stage(e.execution) == SLANG_STAGE_NONE)
        return fail(e.module, "无效显式入口");
      retained.requests.push_back(
          {caors::string(e.module), caors::string(e.function), e.execution});
      if (!digest.text(e.module) || !digest.text(e.function) || !digest.stage(e.execution))
        return bad_hash;
    }
    for (auto root : roots) {
      auto source = read(root);
      if (failure)
        return caors::unexpected{std::move(*failure)};
      if (!source)
        return caors::unexpected{
            build_error{step::read, {caors::string(root), "根模块不存在"}, condition}};
      auto r =
          discover({root, *source, item.macros}, read, item, result.declarations_, result.entries_);
      if (failure)
        return caors::unexpected{std::move(*failure)};
      if (r.failed())
        return fail(root, r.error().message);
    }
  }
  for (auto& [path, value] : reads) {
    if (!digest.text(path) || !digest.number(value.has_value()) || (value && !digest.text(*value)))
      return bad_hash;
    if (value)
      result.dependencies_.push_back({path, std::move(*value)});
  }
  result.revision_ = digest.hash.digest();
  return result;
}
build_result<program_artifact> build_session::compile(const program_plan& plan) {
  return compile_impl(plan, nullptr);
}
build_result<program_artifact> build_session::compile_impl(const program_plan& plan,
                                                           detail::validation_cache* cache) {
  auto fail = [&](step where, caors::string location, caors::string message) {
    return caors::unexpected{
        build_error{where,
                    {std::move(location), std::move(message)},
                    plan.entries_.empty() ? caors::string{} : plan.entries_.front().condition}};
  };
  if (!owns(plan) || active_)
    return fail(step::compile, plan.key().program, "计划不属于当前可用会话");
  activity_guard busy(active_);
  snapshot_reads batch{*snapshot_, plan.entries_.front().condition};
  include_resolver read = std::ref(batch);
  auto& failure = batch.failure;
  auto& inputs = batch.reads;
  auto& root = plan.entries_.front().module;
  auto source = read(root);
  if (failure)
    return caors::unexpected{std::move(*failure)};
  if (!source)
    return fail(step::read, root, "根模块不存在");
  // Tint 可能将不同类型的等长 Uniform 都打包成 uint4 数组。双阶段 WGSL
  // 额外生成同源 SPIR-V 核对字段，验证后丢弃，不计入请求目标或制品摘要。
  auto profiles = plan.targets_;
  bool witness = profiles.size() == 1 && profiles[0].format == gpu::shader_format::wgsl &&
                 plan.entries_.size() == 2;
  if (witness)
    profiles.insert(profiles.begin(), target_profile{gpu::shader_format::spirv, "portable"});
  auto output = with_module<program_artifact>(
      {root, *source, plan.variant_.macros}, read,
      [&](slang::IModule* first, slang::ISession* session, ComPtr<slang::IBlob>& log,
          sources& files, auto error) -> caors::result<program_artifact, diagnostic> {
        // 所有模块与入口共用一次链接，阶段顺序沿用规范化的 Program。
        caors::vector<slang::IComponentType*> parts{first};
        caors::vector<ComPtr<slang::IEntryPoint>> points;
        for (auto& e : plan.entries_) {
          auto* module = first;
          if (e.module != root) {
            auto extra = read(e.module);
            if (!extra)
              return caors::unexpected{diagnostic{e.module, "根模块不可用"}};
            module = session->loadModuleFromSourceString("granit_fragment", e.module.c_str(),
                                                         extra->c_str(), log.writeRef());
            if (!module)
              return error();
            parts.push_back(module);
          }
          auto& point = points.emplace_back();
          if (SLANG_FAILED(module->findAndCheckEntryPoint(e.function.c_str(),
                                                          native_stage(e.execution),
                                                          point.writeRef(), log.writeRef())) ||
              !point)
            return error();
          auto* fn = point->getFunctionReflection();
          if (!fn || signature(fn) != e.signature)
            return caors::unexpected{diagnostic{e.function, "计划入口签名失效"}};
        }
        // parts 借用特化结果到组合链接结束，仅为实际特化的入口保活。
        caors::vector<ComPtr<slang::IComponentType>> specialized;
        specialized.reserve(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
          auto& point = points[i];
          auto& args = plan.arguments_[i];
          auto& name = plan.entries_[i].function;
          auto count = point->getSpecializationParamCount();
          if (count != static_cast<SlangInt>(args.size()))
            return caors::unexpected{diagnostic{name, "入口泛型实参数量不符，期望 " +
                                                          caors::string(std::to_string(count))}};
          if (args.empty()) {
            parts.push_back(point.get());
            continue;
          }
          auto* generic = point->getFunctionReflection()->getGenericContainer();
          auto* decl = generic ? generic->asDecl() : nullptr;
          if (!decl ||
              generic->getTypeParameterCount() + generic->getValueParameterCount() != args.size())
            return caors::unexpected{diagnostic{name, "不支持的入口泛型声明"}};
          caors::vector<caors::string> expressions;
          for (unsigned j = 0; j < decl->getChildrenCount(); ++j) {
            auto* slot = decl->getChild(j);
            // Slang 将匿名类型约束列在形参之间，约束由 specialize 检查。
            if (!slot->getName())
              continue;
            if (expressions.size() >= args.size())
              return caors::unexpected{diagnostic{name, "入口泛型槽位过多"}};
            auto expr = argument_text(slot, args[expressions.size()]);
            if (!expr)
              return caors::unexpected{
                  diagnostic{name, "泛型实参类型不符，形参 " + caors::string(slot->getName())}};
            expressions.push_back(std::move(*expr));
          }
          if (expressions.size() != args.size())
            return caors::unexpected{diagnostic{name, "入口泛型槽位缺失"}};
          caors::vector<slang::SpecializationArg> inputs;
          for (auto& expr : expressions)
            inputs.push_back(slang::SpecializationArg::fromExpr(expr.c_str()));
          auto& component = specialized.emplace_back();
          if (SLANG_FAILED(
                  point->specialize(inputs.data(), count, component.writeRef(), log.writeRef())) ||
              !component)
            return error();
          parts.push_back(component.get());
        }
        ComPtr<slang::IComponentType> composite, linked;
        if (SLANG_FAILED(session->createCompositeComponentType(
                parts.data(), static_cast<SlangInt>(parts.size()), composite.writeRef(),
                log.writeRef())) ||
            SLANG_FAILED(composite->link(linked.writeRef(), log.writeRef())))
          return error();
        program_artifact result;
        result.key = plan.key();
        for (auto& profile : profiles) {
          auto* target = detail::find_target(profile.format);
          if (!target)
            return caors::unexpected{diagnostic{plan.key().program, "未知编译目标"}};
          auto index = detail::target_slot(*target);
          auto* layout = linked->getLayout(index, log.writeRef());
          if (!layout || layout->getEntryPointCount() != points.size())
            return error();
          auto& target_result = result.targets.emplace_back();
          target_result.profile = profile;
          for (std::size_t i = 0; i < points.size(); ++i) {
            auto& e = plan.entries_[i];
            if (layout->getEntryPointByIndex(static_cast<unsigned>(i))->getStage() !=
                native_stage(e.execution))
              return caors::unexpected{diagnostic{e.function, "链接入口阶段不符"}};
            ComPtr<slang::IBlob> code;
            if (SLANG_FAILED(linked->getEntryPointCode(static_cast<SlangInt>(i), index,
                                                       code.writeRef(), log.writeRef())) ||
                !code || !code->getBufferSize() || files.failed)
              return error();
            auto& entry = target_result.entries.emplace_back();
            entry.source = e;
            entry.arguments_ = plan.arguments_[i];
            // 全局布局包含同一程序其他阶段的声明，必须按本入口的使用记录过滤。
            ComPtr<slang::IMetadata> metadata;
            for (unsigned j = 0; j < layout->getParameterCount(); ++j) {
              auto* param = layout->getParameterByIndex(j);
              constexpr auto category = slang::ParameterCategory::SpecializationConstant;
              if (param->getCategory() != category)
                continue;
              if (!metadata &&
                  (SLANG_FAILED(linked->getEntryPointMetadata(
                       static_cast<SlangInt>(i), index, metadata.writeRef(), log.writeRef())) ||
                   !metadata))
                return error();
              auto id = param->getOffset(category);
              bool used = false;
              if (id > 65535 || SLANG_FAILED(metadata->isParameterLocationUsed(
                                    SLANG_PARAMETER_CATEGORY_SPECIALIZATION_CONSTANT, 0, id, used)))
                return caors::unexpected{diagnostic{e.function, "特化项编号或入口使用记录无效"}};
              if (!used)
                continue;
              auto* variable = param->getVariable();
              auto* type = variable->getType();
              ComPtr<slang::IBlob> initial;
              if (!param->getName() || !*param->getName() || e.execution == stage::compute ||
                  !type || type->getKind() != slang::TypeReflection::Kind::Scalar ||
                  type->getScalarType() != slang::TypeReflection::Int32 ||
                  SLANG_FAILED(variable->getDefaultValueBlob(initial.writeRef())) || !initial ||
                  initial->getBufferSize() != sizeof(std::int32_t))
                return caors::unexpected{
                    diagnostic{e.function, "仅支持具名且有默认值的图形管线 int32 特化项"}};
              std::int32_t value;
              std::memcpy(&value, initial->getBufferPointer(), sizeof(value));
              entry.constants.push_back({param->getName(), static_cast<std::uint32_t>(id), value});
            }
            std::ranges::sort(entry.constants, {}, &specialization_constant::name);
            if (!target->extract(*code.get(), entry.code_))
              return caors::unexpected{
                  diagnostic{e.function, caors::string(target->name) + " 输出无效"}};
          }
        }
        return result;
      });
  if (failure)
    return caors::unexpected{std::move(*failure)};
  if (output.failed())
    return fail(step::compile, plan.key().program,
                output.error().location + " " + output.error().message);
  auto& artifact = output.value();
  for (auto& path : batch.order) {
    auto& value = inputs.at(path);
    auto& lookup = artifact.lookups.emplace_back(source_lookup{path, {}});
    if (value) {
      auto digest = caors::sha256(std::as_bytes(std::span(*value)));
      if (digest.failed())
        return fail(step::compile, path, "依赖摘要失败");
      lookup.content = digest.value();
    }
  }
  for (auto& [path, value] : inputs)
    if (value)
      artifact.dependencies.push_back({path, std::move(*value)});
  auto checked = detail::artifact_validator::validate(artifact, tools_, plan.request_fingerprint(),
                                                      witness, cache);
  if (checked.failed()) {
    checked.error().condition = plan.entries_.front().condition;
    return caors::unexpected{std::move(checked.error())};
  }
  return std::move(artifact);
}

build_result<program_build_result> program_cache::compile(build_session& session,
                                                          const program_plan& plan) {
  if (thread_ != std::this_thread::get_id() || active_ || !session.owns(plan) || session.active_)
    return caors::unexpected{build_error{
        step::compile, {plan.key().program, "缓存或会话不可用，或计划不属于当前会话"}, {}}};
  activity_guard busy(active_);
  return compile_one(session, plan);
}

build_result<program_build_result> program_cache::compile_one(build_session& session,
                                                              const program_plan& plan) {
  const auto& tools = session.tools_;
  const bool web = std::ranges::any_of(plan.targets(), [](const auto& profile) {
    return profile.format == gpu::shader_format::wgsl;
  });
  auto matches = [&](const entry& e) {
    return e.request == plan.request_fingerprint() && e.artifact->key == plan.key() &&
           e.tools.spirv_opt == tools.spirv_opt && e.tools.spirv_val == tools.spirv_val &&
           (!web || e.tools.tint == tools.tint) &&
           (e.creator.lock() == session.snapshot_ ||
            (tools.revision && tools.revision == e.tools.revision));
  };
  // 优先匹配相同分析快照。快照变化时旧记录只是候选，依赖不同必须冷构建。
  auto found = std::ranges::find_if(
      entries_, [&](const entry& e) { return e.plan == plan.fingerprint() && matches(e); });
  if (found == entries_.end())
    found = std::ranges::find_if(entries_, matches);
  if (found != entries_.end()) {
    activity_guard checking(session.active_);
    const auto& condition = found->artifact->targets.front().entries.front().source.condition;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(tools.spirv_val, ec) ||
        (!tools.spirv_opt.empty() &&
         std::ranges::any_of(plan.targets(),
                             [](const auto& t) { return t.format == gpu::shader_format::spirv; }) &&
         !std::filesystem::is_regular_file(tools.spirv_opt, ec)) ||
        (web && !std::filesystem::is_regular_file(tools.tint, ec)))
      return caors::unexpected{
          build_error{step::validate, {plan.key().program, "缺少已锁定的验证器"}, condition}};
    // 同一修订承诺路径集合与正文不变。若宿主违反承诺，要求重新分析，避免混用新旧输入。
    snapshot_reads batch{*session.snapshot_, condition};
    bool changed = false;
    for (auto& lookup : found->artifact->lookups) {
      auto value = batch.query(lookup.path);
      if (batch.failure)
        return caors::unexpected{std::move(*batch.failure)};
      if (value.has_value() == lookup.content.has_value()) {
        if (!value)
          continue;
        auto digest = caors::sha256(std::as_bytes(std::span(*value)));
        if (digest.ok() && digest.value() == *lookup.content)
          continue;
      }
      if (found->plan == plan.fingerprint() || found->creator.lock() == session.snapshot_)
        return caors::unexpected{build_error{
            step::read, {lookup.path, "源码快照不一致，请更新修订并重新分析"}, condition}};
      changed = true;
      break;
    }
    if (!changed) {
      found->plan = plan.fingerprint();
      found->creator = session.snapshot_;
      entries_.splice(entries_.begin(), entries_, found);
      return program_build_result{entries_.front().artifact, true};
    }
  }

  auto result = session.compile(plan);
  if (result.failed())
    return caors::unexpected{std::move(result.error())};
  auto artifact = std::make_shared<const program_artifact>(std::move(result).value());
  if (capacity_) {
    entries_.push_front(
        {plan.fingerprint(), session.snapshot_, tools, plan.request_fingerprint(), artifact});
    if (entries_.size() > capacity_)
      entries_.pop_back();
  }
  return program_build_result{std::move(artifact), false};
}
build_result<caors::vector<batch_item>>
program_cache::compile_batch(build_session& session, const shader_definition& shader,
                             std::span<const batch_request> requests,
                             const batch_options& options) {
  auto fail = [](const char* message) {
    return caors::unexpected{build_error{step::plan, {"batch", message}, {}}};
  };
  if (thread_ != std::this_thread::get_id() || active_ || !session.snapshot_ ||
      session.thread_ != thread_ || session.active_)
    return fail("缓存或会话不可用");
  activity_guard busy(active_);
  caors::vector<std::size_t> sizes;
  std::size_t total = 0;
  for (auto& request : requests) {
    if (std::ranges::any_of(request.axes, [](auto axis) { return axis.empty(); })) {
      sizes.push_back(0);
      continue;
    }
    std::size_t count = 1;
    for (auto axis : request.axes) {
      if (count > (options.limit - total) / axis.size())
        return fail("展开数量超限");
      count *= axis.size();
    }
    if (count > options.limit - total)
      return fail("请求数量超限");
    total += count;
    sizes.push_back(count);
  }
  caors::vector<batch_item> results;
  if (total > results.max_size())
    return fail("结果数量超限");
  results.reserve(total);
  caors::map<caors::sha256_digest, std::size_t> unique;
  bool stopped = false;
  for (std::size_t i = 0; i < requests.size(); ++i) {
    auto& request = requests[i];
    auto base = request.base;
    caors::vector<feature_input> inputs(base.inputs.begin(), base.inputs.end());
    auto fixed = inputs.size();
    inputs.resize(fixed + request.axes.size());
    base.inputs = inputs;
    for (std::size_t n = 0; n < sizes[i]; ++n) {
      auto& item = results.emplace_back(batch_item{i, n});
      if (stopped)
        continue;
      auto index = n;
      for (auto j = request.axes.size(); j > 0; --j) {
        auto axis = request.axes[j - 1];
        inputs[fixed + j - 1] = axis[index % axis.size()];
        index /= axis.size();
      }
      auto plan = session.plan(shader, base);
      if (plan.failed()) {
        item.status = batch_status::failed;
        item.error = std::move(plan.error());
        continue;
      }
      if (options.select) {
        activity_guard checking(session.active_);
        auto action = options.select(plan.value());
        if (action == batch_action::stop) {
          stopped = true;
          continue;
        }
        if (action == batch_action::skip) {
          item.status = batch_status::skipped;
          continue;
        }
        if (action != batch_action::build)
          return fail("未知筛选结果");
      }
      auto [prior, inserted] = unique.try_emplace(plan.value().fingerprint(), results.size() - 1);
      if (!inserted) {
        auto& first = results[prior->second];
        item.artifact = first.artifact;
        item.error = first.error;
        item.status = item.error ? batch_status::failed : batch_status::duplicate;
        continue;
      }
      auto result = compile_one(session, plan.value());
      if (result.failed()) {
        item.status = batch_status::failed;
        item.error = std::move(result.error());
        continue;
      }
      item.artifact = result.value().artifact;
      item.status = result.value().reused ? batch_status::cached : batch_status::compiled;
    }
  }
  return results;
}
} // namespace granit::shader_tools
