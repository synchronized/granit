// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "macro.h"
#include <algorithm>
#include <cstring>
#include <granit/shader_tools/compiler.h>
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
}
caors::result<compiled_shader, diagnostic> compile_slang(compile_input input,
                                                         const include_resolver& resolve) {
  auto fail = [&](std::string message) {
    return caors::unexpected{diagnostic{std::string(input.path), std::move(message)}};
  };
  if (!logical(input.path) || !detail::valid_macro(input.entry) || input.source.empty() ||
      input.source.find('\0') != input.source.npos)
    return fail("无效 Slang 输入或入口");
  SlangStage stage_id;
  switch (input.target) {
  case stage::vertex:
    stage_id = SLANG_STAGE_VERTEX;
    break;
  case stage::fragment:
    stage_id = SLANG_STAGE_FRAGMENT;
    break;
  case stage::compute:
    stage_id = SLANG_STAGE_COMPUTE;
    break;
  default:
    return fail("未知阶段");
  }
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
  thread_local ComPtr<slang::IGlobalSession> global;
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
  std::string path(input.path), source(input.source), entry(input.entry);
  auto* module = session->loadModuleFromSourceString("granit_input", path.c_str(), source.c_str(),
                                                     log.writeRef());
  if (!module || files.failed)
    return error();
  ComPtr<slang::IEntryPoint> point;
  if (SLANG_FAILED(module->findAndCheckEntryPoint(entry.c_str(), stage_id, point.writeRef(),
                                                  log.writeRef())))
    return error();
  slang::IComponentType* parts[] = {module, point};
  ComPtr<slang::IComponentType> program, linked;
  if (SLANG_FAILED(
          session->createCompositeComponentType(parts, 2, program.writeRef(), log.writeRef())) ||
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
      SLANG_FAILED(linked->getEntryPointCode(0, 1, web.writeRef(), log.writeRef())) || files.failed)
    return error();
  compiled_shader output;
  output.wgsl = text(web);
  if (!binary || binary->getBufferSize() < 20 || binary->getBufferSize() % 4 || output.wgsl.empty())
    return fail("双目标输出无效");
  output.spirv.resize(binary->getBufferSize() / 4);
  std::memcpy(output.spirv.data(), binary->getBufferPointer(), binary->getBufferSize());
  if (output.spirv.front() != 0x07230203u)
    return fail("目标格式错误");
  output.includes = std::move(files.files);
  return output;
}
} // namespace granit::shader_tools
