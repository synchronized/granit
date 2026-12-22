// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/string.h>
#include <string>
#include <string_view>

namespace granit::detail::standard_program {
inline constexpr char shader[] = "standard";
// 标准库的离线构建与运行时查询必须使用同一名称。
inline caors::string name(std::string_view vertex, std::string_view fragment) {
  caors::string result;
  result.reserve(vertex.size() + fragment.size() + 1);
  result.append(vertex).push_back('_');
  result.append(fragment);
  return result;
}
} // namespace granit::detail::standard_program
