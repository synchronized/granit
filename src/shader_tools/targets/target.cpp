// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "target.h"
#include <caors/containers/vector.h>
#include <caors/platform/config.h>
#include <fstream>
#if CAORS_PLATFORM_WINDOWS
#include <process.h>
#else
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace granit::shader_tools::detail {
namespace fs = std::filesystem;

const compiler_target* find_target(shader_format format) noexcept {
  for (auto* target : targets)
    if (target->format == format)
      return target;
  return nullptr;
}

SlangInt target_slot(const compiler_target& target) noexcept {
  auto it = std::ranges::find(targets, &target);
  return it == targets.end() ? -1 : it - targets.begin();
}
// 直接传递参数，避免将宿主路径拼成 shell 命令。
bool run(caors::vector<fs::path> args) {
  if (!args.front().is_absolute() ||
      args.front().native().find(fs::path::value_type{}) != fs::path::string_type::npos ||
      !fs::is_regular_file(args.front()))
    return false;
#if CAORS_PLATFORM_WINDOWS
  caors::vector<std::wstring> quoted;
  for (auto& p : args)
    quoted.push_back(L"\"" + p.native() + L"\"");
  caors::vector<const wchar_t*> argv;
  for (auto& arg : quoted)
    argv.push_back(arg.c_str());
  argv.push_back(nullptr);
  return _wspawnv(_P_WAIT, args.front().c_str(), argv.data()) == 0;
#else
  caors::vector<char*> argv;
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
bool write(const fs::path& path, std::span<const std::byte> data) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  out.close();
  return out.good();
}
} // namespace granit::shader_tools::detail
