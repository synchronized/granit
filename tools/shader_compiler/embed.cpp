// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "commands.h"
#include <algorithm>
#include <ostream>
#include <stdexcept>

namespace granit::cli {
namespace {
// 只生成可移植的 C++20 ASCII 标识符。拒绝保留名称和可能注入额外声明的输入。
bool valid_namespace(std::string_view ns) {
  constexpr std::string_view keywords[] = {"alignas",       "alignof",     "and",
                                           "and_eq",        "asm",         "auto",
                                           "bitand",        "bitor",       "bool",
                                           "break",         "case",        "catch",
                                           "char",          "char8_t",     "char16_t",
                                           "char32_t",      "class",       "compl",
                                           "concept",       "const",       "consteval",
                                           "constexpr",     "constinit",   "const_cast",
                                           "continue",      "co_await",    "co_return",
                                           "co_yield",      "decltype",    "default",
                                           "delete",        "do",          "double",
                                           "dynamic_cast",  "else",        "enum",
                                           "explicit",      "export",      "extern",
                                           "false",         "float",       "for",
                                           "friend",        "goto",        "if",
                                           "inline",        "int",         "long",
                                           "mutable",       "namespace",   "new",
                                           "noexcept",      "not",         "not_eq",
                                           "nullptr",       "operator",    "or",
                                           "or_eq",         "private",     "protected",
                                           "public",        "register",    "reinterpret_cast",
                                           "requires",      "return",      "short",
                                           "signed",        "sizeof",      "static",
                                           "static_assert", "static_cast", "struct",
                                           "switch",        "template",    "this",
                                           "thread_local",  "throw",       "true",
                                           "try",           "typedef",     "typeid",
                                           "typename",      "union",       "unsigned",
                                           "using",         "virtual",     "void",
                                           "volatile",      "wchar_t",     "while",
                                           "xor",           "xor_eq"};
  if (ns == "std" || ns.starts_with("std::"))
    return false;
  for (;;) {
    auto end = ns.find("::");
    auto id = ns.substr(0, end);
    if (id.empty() || id.front() == '_' || (id.front() >= '0' && id.front() <= '9') ||
        id.find("__") != id.npos ||
        id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") !=
            id.npos)
      return false;
    if (std::ranges::find(keywords, id) != std::end(keywords))
      return false;
    if (end == ns.npos)
      return true;
    ns.remove_prefix(end + 2);
  }
}
} // namespace

void embed(std::span<const std::byte> bytes, const fs::path& header, std::string_view ns) {
  if (!valid_namespace(ns))
    throw std::runtime_error("无效的 C++ 着色器命名空间");
  write_output(header, [&](std::ostream& out) {
    out << "#pragma once\n#include <granit/gpu/shader_library.h>\n"
           "namespace "
        << ns << " {\ninline constexpr unsigned char bytes[] = {\n";
    unsigned column = 0;
    for (auto b : bytes)
      out << std::to_integer<unsigned>(b) << "," << (++column % 20 ? ' ' : '\n');
    out << "\n};\ninline auto archive() noexcept { return ::std::as_bytes(::std::span(bytes)); "
           "}\n}\n";
  });
}
} // namespace granit::cli
