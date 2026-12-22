// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/containers/set.h>
#include <caors/containers/string.h>
#include <future>
#include <granit/shader_tools/compiler.h>
#include <iostream>
#include <set>
#include <slang-com-ptr.h>
#include <slang.h>
#include <stdexcept>
#include <thread>

namespace {
namespace st = granit::shader_tools;
using Slang::ComPtr;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}

// 同一模块名在不同条件下重新加载，检查 SDK 会话是否隔离入口。
caors::set<caors::string> discover(slang::IGlobalSession& global, const char* flag,
                                   bool expand = false) {
  caors::string source = R"(
#if MODE != 0
[shader("vertex")] float4 vs() : SV_Position { return 0; }
#endif
#if MODE == 0 || MODE >= 2
[shader("fragment")] float4 fs() : SV_Target { return MODE; }
#endif
float4 plain() : SV_Target { return 0; }
)";
  if (expand)
    source += R"([shader("fragment")] float4 extra() : SV_Target { return 0; })";
  slang::PreprocessorMacroDesc macro{"MODE", flag};
  slang::SessionDesc desc;
  desc.preprocessorMacros = &macro;
  desc.preprocessorMacroCount = 1;
  ComPtr<slang::ISession> session;
  check(SLANG_SUCCEEDED(global.createSession(desc, session.writeRef())), "session");
  auto* module = session->loadModuleFromSourceString("probe", "probe.slang", source.c_str());
  check(module != nullptr, "module");
  caors::set<caors::string> names;
  for (SlangInt32 i = 0; i < module->getDefinedEntryPointCount(); ++i) {
    ComPtr<slang::IEntryPoint> point;
    check(SLANG_SUCCEEDED(module->getDefinedEntryPoint(i, point.writeRef())), "enumerate");
    names.emplace(point->getFunctionReflection()->getName());
  }
  ComPtr<slang::IEntryPoint> plain;
  check(SLANG_SUCCEEDED(module->findAndCheckEntryPoint("plain", SLANG_STAGE_FRAGMENT,
                                                       plain.writeRef(), nullptr)),
        "explicit");
  return names;
}

// 固定一个模块、一个 Program 键和无重载签名。只核对同一条件的入口与历史配对。
struct pairing {
  caors::string vertex, fragment;
  bool operator==(const pairing&) const = default;
};
bool accepts(const caors::set<caors::string>& visible, const pairing& selected,
             const std::optional<pairing>& previous = {}) {
  return visible.contains(selected.vertex) && visible.contains(selected.fragment) &&
         (!previous || selected == *previous);
}

struct request {
  caors::string source, entry;
  std::uint32_t value;
  bool operator==(const request&) const = default;
};
struct identity {};
struct plan {
  std::weak_ptr<identity> creator;
  request input;
};
enum class status { foreign, stale, ready };

// 固定路径、阶段、宏名、目标和工具链，直接比较剩余字段，避免假设正式摘要编码。
class session {
  std::shared_ptr<identity> id = std::make_shared<identity>();
  std::thread::id thread = std::this_thread::get_id();

public:
  session() = default;
  session(session&&) = default;
  session& operator=(session&&) = default;
  plan make(request input) const {
    check(id && thread == std::this_thread::get_id(), "invalid session");
    return {id, std::move(input)};
  }
  status verify(const plan& p, const request& frozen) const {
    if (!id || thread != std::this_thread::get_id() || p.creator.lock() != id)
      return status::foreign;
    return p.input == frozen ? status::ready : status::stale;
  }
  st::compiled_shader compile(const plan& p, const request& frozen) const {
    check(verify(p, frozen) == status::ready, "rejected");
    const st::shader_macro macros[] = {{"VALUE", p.input.value}};
    auto result = st::compile_slang(
        {"probe.slang", p.input.source, st::stage::fragment, p.input.entry, macros});
    if (result.failed())
      throw std::runtime_error(result.error().message.c_str());
    return std::move(result.value());
  }
};

plan collect() {
  session source, dest;
  request local{"[shader(\"fragment\")] float4 shade() : SV_Target { return float4(VALUE,0,0,1); }",
                "shade", 1};
  auto p = source.make(local);
  auto old = dest.make(local);
  check(dest.verify(p, local) == status::foreign, "same input");
  check(std::async(std::launch::async, [&] { return source.verify(p, local); }).get() ==
            status::foreign,
        "thread");
  session moved(std::move(source));
  dest = std::move(moved);
  check(dest.verify(old, local) == status::foreign && source.verify(p, local) == status::foreign &&
            moved.verify(p, local) == status::foreign && dest.verify(p, local) == status::ready,
        "move");
  return p;
}

st::compiled_shader worker(request frozen) {
  session current;
  auto changed = frozen;
  changed.source += "\n";
  check(current.verify(current.make(changed), frozen) == status::stale, "source");
  changed = frozen;
  ++changed.value;
  check(current.verify(current.make(changed), frozen) == status::stale, "macro");
  return current.compile(current.make(frozen), frozen);
}
}

int main() try {
  ComPtr<slang::IGlobalSession> global;
  check(SLANG_SUCCEEDED(slang::createGlobalSession(global.writeRef())), "global");
  const pairing saved{"vs", "fs"};
  auto vertex = discover(*global.get(), "1"), fragment = discover(*global.get(), "0");
  check(vertex == caors::set<caors::string>{"vs"} && fragment == caors::set<caors::string>{"fs"} &&
            !accepts(vertex, saved) && !accepts(fragment, saved),
        "conditional");
  check(accepts(discover(*global.get(), "2"), saved), "initial");
  auto expanded = discover(*global.get(), "2", true);
  check(accepts(expanded, saved, saved) && accepts(expanded, {"vs", "extra"}) &&
            !accepts(expanded, {"vs", "extra"}, saved),
        "reimport");
  auto expired = collect();
  session other;
  check(expired.creator.expired() && other.verify(expired, expired.input) == status::foreign,
        "expired");
  auto a = std::async(std::launch::async, worker, expired.input);
  auto b = std::async(std::launch::async, worker, expired.input);
  expired.input = {};
  auto first = a.get(), second = b.get();
  check(!first.spirv.empty() && !first.wgsl.empty() && first.spirv == second.spirv &&
            first.wgsl == second.wgsl,
        "outputs");
  std::cout << "session-probe-ok\n";
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
