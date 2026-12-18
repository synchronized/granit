// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "macro.h"
#include <granit/shader_tools/compiler.h>
#include <unordered_set>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <winrt/base.h>
#endif
#include <algorithm>
#include <atomic>
#include <cstring>
#include <dxcapi.h>
#include <filesystem>

namespace granit::shader_tools {
namespace {
// DXC 在 Windows 通过编译器扩展为接口提供 GUID。
#if defined(_WIN32)
#define GRANIT_DXC_IID(type) static_cast<REFIID>(winrt::guid_of<type>())
#else
#define GRANIT_DXC_IID(type) __uuidof(type)
#endif
template <class T> struct handle {
  T* ptr{};
  handle() = default;
  handle(const handle&) = delete;
  handle& operator=(const handle&) = delete;
  ~handle() {
    if (ptr)
      ptr->Release();
  }
  void** output() { return reinterpret_cast<void**>(&ptr); }
  T* operator->() const { return ptr; }
};
class includes final : public IDxcIncludeHandler {
  std::atomic<ULONG> refs{1};
  IDxcUtils& utils;
  const include_resolver& resolve;
  std::vector<dependency>& files;

public:
  includes(IDxcUtils& u, const include_resolver& r, std::vector<dependency>& f)
      : utils(u), resolve(r), files(f) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    if (!out)
      return E_POINTER;
    *out = nullptr;
    if (id != GRANIT_DXC_IID(IUnknown) && id != GRANIT_DXC_IID(IDxcIncludeHandler))
      return E_NOINTERFACE;
    *out = static_cast<IDxcIncludeHandler*>(this);
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  ULONG STDMETHODCALLTYPE Release() override {
    auto left = --refs;
    if (!left)
      delete this;
    return left;
  }
  HRESULT STDMETHODCALLTYPE LoadSource(LPCWSTR requested, IDxcBlob** out) override {
    *out = nullptr;
    try {
      if (!resolve)
        return E_FAIL;
      auto path = std::filesystem::path(requested).lexically_normal().generic_u8string();
      std::string name(reinterpret_cast<const char*>(path.data()), path.size());
      auto found = std::ranges::find(files, name, &dependency::path);
      if (found == files.end()) {
        auto text = resolve(name);
        if (!text || text->size() > UINT32_MAX || text->find(char{}) != text->npos)
          return E_FAIL;
        files.push_back({name, std::move(*text)});
        found = files.end() - 1;
      }
      IDxcBlobEncoding* blob{};
      auto hr = utils.CreateBlob(found->text.data(), static_cast<UINT32>(found->text.size()),
                                 DXC_CP_UTF8, &blob);
      *out = blob;
      return hr;
    } catch (...) {
      // 用户解析器的异常不能穿越 DXC 回调边界。
      return E_FAIL;
    }
  }
};
}
caors::result<compiled_shader, diagnostic> compile_hlsl(compile_input input,
                                                        const include_resolver& resolve) {
  auto fail = [&](std::string message) {
    return caors::unexpected{diagnostic{std::string(input.path), std::move(message)}};
  };
  auto valid = [](std::string_view s) { return !s.empty() && s.find(char{}) == s.npos; };
  if (!valid(input.path) || input.path.find_first_of("-/@\\") == 0 ||
      input.path.find(':') != input.path.npos || !valid(input.source) || !valid(input.entry) ||
      (input.entry.front() >= '0' && input.entry.front() <= '9') ||
      input.entry.find_first_not_of(
          "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != input.entry.npos)
    return fail("无效 HLSL 输入或入口");
  LPCWSTR profile{};
  switch (input.target) {
  case stage::vertex:
    profile = L"vs_6_0";
    break;
  case stage::fragment:
    profile = L"ps_6_0";
    break;
  case stage::compute:
    profile = L"cs_6_0";
    break;
  default:
    return fail("未知阶段");
  }
  handle<IDxcUtils> utils;
  handle<IDxcCompiler3> compiler;
  if (FAILED(DxcCreateInstance(CLSID_DxcUtils, GRANIT_DXC_IID(IDxcUtils), utils.output())) ||
      FAILED(
          DxcCreateInstance(CLSID_DxcCompiler, GRANIT_DXC_IID(IDxcCompiler3), compiler.output())))
    return fail("无法创建 DXC 编译器");
  compiled_shader output;
  handle<IDxcIncludeHandler> resolver;
  resolver.ptr = new includes(*utils.ptr, resolve, output.includes);
  std::wstring entry(input.entry.begin(), input.entry.end());
  auto path = std::filesystem::path(std::u8string(input.path.begin(), input.path.end())).wstring();
  std::vector<LPCWSTR> args = {path.c_str(),  L"-spirv", L"-fspv-target-env=vulkan1.1",
                               L"-T",         profile,   L"-E",
                               entry.c_str(), L"-WX"};
  std::unordered_set<std::string_view> seen;
  std::vector<std::wstring> definitions;
  // DXC 在 Compile 返回前借用各字符串的地址。避免扩容移动短字符串。
  definitions.reserve(input.macros.size());
  for (const auto& macro : input.macros) {
    if (!detail::valid_macro(macro.name) || !seen.insert(macro.name).second)
      return fail("无效或重复的宏名称 " + macro.name);
    auto& value = definitions.emplace_back(macro.name.begin(), macro.name.end());
    value += L"=" + std::to_wstring(macro.value);
    args.push_back(L"-D");
    args.push_back(value.c_str());
  }
  DxcBuffer source{input.source.data(), input.source.size(), DXC_CP_UTF8};
  handle<IDxcResult> result;
  if (FAILED(compiler->Compile(&source, args.data(), static_cast<UINT32>(std::size(args)),
                               resolver.ptr, GRANIT_DXC_IID(IDxcResult), result.output())))
    return fail("DXC 调用失败");
  HRESULT status{};
  if (FAILED(result->GetStatus(&status)) || FAILED(status)) {
    handle<IDxcBlobUtf8> log;
    if (SUCCEEDED(result->GetOutput(DXC_OUT_ERRORS, GRANIT_DXC_IID(IDxcBlobUtf8), log.output(),
                                    nullptr)) &&
        log.ptr && log->GetStringLength())
      return fail(std::string(log->GetStringPointer(), log->GetStringLength()));
    return fail("HLSL 编译失败");
  }
  handle<IDxcBlob> blob;
  if (FAILED(result->GetResult(&blob.ptr)) || !blob.ptr || blob->GetBufferSize() < 20 ||
      blob->GetBufferSize() % 4)
    return fail("SPIR-V 输出无效");
  output.spirv.resize(blob->GetBufferSize() / 4);
  std::memcpy(output.spirv.data(), blob->GetBufferPointer(), blob->GetBufferSize());
  if (output.spirv.front() != 0x07230203u)
    return fail("目标格式错误");
  return output;
}
} // namespace granit::shader_tools
