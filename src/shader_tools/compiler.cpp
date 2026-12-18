// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "input_hash.h"
#include "macro.h"
#include <algorithm>
#include <cstring>
#include <granit/shader_tools/compiler.h>
#include <map>
#include <slang-com-ptr.h>
#include <slang.h>
#include <unordered_set>

namespace granit::shader_tools {
namespace {
using Slang::ComPtr;

bool logical(std::string_view path) {
  return !path.empty() && path.front() != '/' && path.front() != '-' && path.front() != '@' &&
         path.find_first_of(":\\") == path.npos && path.find('\0') == path.npos && path != ".." &&
         !path.starts_with("../") && !path.ends_with("/..") && path.find("/../") == path.npos;
}

// 会话及其所有编译对象都在本次调用内释放，文件系统借用至会话销毁。
struct sources final : ISlangFileSystem {
  const include_resolver& resolve;
  std::vector<dependency> files;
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
      std::string name(path);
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
std::string text(ISlangBlob* blob) {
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
  auto fail = [&](std::string message) {
    return caors::unexpected{diagnostic{std::string(input.path), std::move(message)}};
  };
  std::unordered_set<std::string_view> seen;
  std::vector<std::string> values;
  std::vector<slang::PreprocessorMacroDesc> macros;
  values.reserve(input.macros.size());
  for (auto& macro : input.macros) {
    if (!detail::valid_macro(macro.name) || !seen.insert(macro.name).second)
      return fail("无效或重复的宏名称 " + macro.name);
    macros.push_back(
        {macro.name.c_str(), values.emplace_back(std::to_string(macro.value)).c_str()});
  }

  // 仅复用线程内的编译器基础状态。独立会话隔离宏、导入和失败结果。
  if (!global && SLANG_FAILED(slang::createGlobalSession(global.writeRef())))
    return fail("无法创建 Slang 编译器");
  sources files(resolve);
  slang::TargetDesc targets[2];
  targets[0].format = SLANG_SPIRV;
  targets[0].profile = global->findProfile("spirv_1_3");
  targets[1].format = SLANG_WGSL;
  using option = slang::CompilerOptionName;
  using kind = slang::CompilerOptionValueKind;
  slang::CompilerOptionEntry options[] = {{option::VulkanUseEntryPointName, {kind::Int, 1}},
                                          {option::WarningsAsErrors, {kind::String, 0, 0, "all"}}};
  slang::SessionDesc config;
  config.fileSystem = &files;
  config.targets = targets;
  config.targetCount = 2;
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
  std::string path(input.path), source(input.source);
  auto* module = session->loadModuleFromSourceString("granit_input", path.c_str(), source.c_str(),
                                                     log.writeRef());
  if (!module || files.failed)
    return error();
  return action(module, session.get(), log, files, error);
}
}
caors::result<compiled_shader, diagnostic> compile_slang(compile_input input,
                                                         const include_resolver& resolve) {
  auto fail = [&](std::string message) {
    return caors::unexpected{diagnostic{std::string(input.path), std::move(message)}};
  };
  if (!logical(input.path) || !detail::valid_macro(input.entry) || input.source.empty() ||
      input.source.find('\0') != input.source.npos)
    return fail("无效 Slang 输入或入口");
  auto stage_id = native_stage(input.target);
  if (stage_id == SLANG_STAGE_NONE)
    return fail("未知阶段");
  return with_module<compiled_shader>(
      {input.path, input.source, input.macros}, resolve,
      [&](slang::IModule* module, slang::ISession* session, ComPtr<slang::IBlob>& log,
          sources& files, auto error) -> caors::result<compiled_shader, diagnostic> {
        std::string entry(input.entry);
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
        for (int index : {0, 1}) {
          auto* layout = linked->getLayout(index, log.writeRef());
          if (!layout || layout->getEntryPointCount() != 1)
            return error();
          if (layout->getEntryPointByIndex(0)->getStage() != stage_id)
            return fail("入口声明阶段与请求不一致");
        }
        ComPtr<slang::IBlob> binary, web;
        if (SLANG_FAILED(linked->getEntryPointCode(0, 0, binary.writeRef(), log.writeRef())) ||
            SLANG_FAILED(linked->getEntryPointCode(0, 1, web.writeRef(), log.writeRef())) ||
            files.failed)
          return error();
        compiled_shader output;
        output.wgsl = text(web);
        if (!binary || binary->getBufferSize() < 20 || binary->getBufferSize() % 4 ||
            output.wgsl.empty())
          return fail("双目标输出无效");
        output.spirv.resize(binary->getBufferSize() / 4);
        std::memcpy(output.spirv.data(), binary->getBufferPointer(), binary->getBufferSize());
        if (output.spirv.front() != 0x07230203u)
          return fail("目标格式错误");
        output.includes = std::move(files.files);
        return output;
      });
}

namespace {
std::string signature(slang::FunctionReflection* fn) {
  std::string result;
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
                                         std::vector<declaration>& declarations,
                                         std::vector<entry_ref>& entries) {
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
                {*kind, std::string(input.path), child->getName(), std::string(item.key)});
        }
        auto record = [&](slang::IEntryPoint* point,
                          const entry_request* request) -> caors::result<void, diagnostic> {
          auto* fn = point->getFunctionReflection();
          auto* layout = point->getLayout(0, log.writeRef());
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
            return caors::unexpected{diagnostic{std::string(input.path), "不支持的入口阶段"}};
          }
          auto types = signature(fn);
          if (types.empty())
            return caors::unexpected{diagnostic{std::string(input.path), "无法读取入口签名"}};
          entry_ref entry{std::string(input.path), fn->getName(), std::move(types),
                          std::string(item.key), execution};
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
          std::string name(request.function);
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

build_result<build_session> build_session::open(source_snapshot snapshot) {
  if (!snapshot.read)
    return caors::unexpected{build_error{step::read, {"", "缺少快照读取器"}, {}}};
  return build_session(std::move(snapshot));
}

build_result<source_catalog> build_session::analyze(std::span<const std::string_view> roots,
                                                    std::span<const analysis_case> cases) {
  std::string condition;
  auto fail = [&](std::string_view path, std::string message) {
    return caors::unexpected{
        build_error{step::analyze, {std::string(path), std::move(message)}, condition}};
  };
  if (!snapshot_ || thread_ != std::this_thread::get_id() || active_)
    return fail({}, "会话失效、跨线程或重入");
  active_ = true;
  struct guard {
    bool& active;
    ~guard() { active = false; }
  } reset{active_};
  if (roots.empty())
    return fail({}, "缺少根模块");
  source_catalog result;
  result.snapshot_revision_ = snapshot_->revision;
  std::unordered_set<std::string_view> unique;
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

  // 记录缺失查询，避免不同根或宏条件在同一分析内看见相互矛盾的文件。
  std::map<std::string, std::optional<std::string>, std::less<>> reads;
  std::optional<build_error> failure;
  include_resolver read = [&](std::string_view path) -> std::optional<std::string> {
    if (failure)
      return {};
    auto [it, inserted] = reads.try_emplace(std::string(path));
    if (inserted) {
      try {
        auto r = snapshot_->read(path);
        if (r.failed()) {
          failure = std::move(r.error());
          failure->where = step::read;
          failure->condition = condition;
          if (failure->detail.location.empty())
            failure->detail.location = path;
        } else if (r.value() && r.value()->find('\0') != std::string::npos) {
          failure = build_error{step::read, {std::string(path), "源码含空字符"}, condition};
        } else
          it->second = std::move(r.value());
      } catch (...) {
        failure = build_error{step::read, {std::string(path), "快照读取异常"}, condition};
      }
    }
    return it->second;
  };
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
      retained.requests.push_back({std::string(e.module), std::string(e.function), e.execution});
      if (!digest.text(e.module) || !digest.text(e.function) ||
          !digest.number(static_cast<unsigned>(e.execution)))
        return bad_hash;
    }
    for (auto root : roots) {
      auto source = read(root);
      if (failure)
        return caors::unexpected{std::move(*failure)};
      if (!source)
        return caors::unexpected{
            build_error{step::read, {std::string(root), "根模块不存在"}, condition}};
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
} // namespace granit::shader_tools
