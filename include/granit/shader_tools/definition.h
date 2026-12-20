// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/identity/guid.h>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace granit::shader_tools {
/** 逻辑名称及调用方指定的诊断位置，定义与引用使用相同表示。 */
struct symbol {
  std::string_view name, location;
};
/** 此处仅描述已确认由离线宏实现的有限选择。 */
enum class feature_source { unknown, material, geometry, technique, profile };
struct feature_encoding {
  std::uint32_t value, macro_value;
};
/** GUID 为逻辑身份，名称只供本定义内引用。无默认值时消费该维度的程序必须显式供值。 */
struct feature_definition {
  symbol id;
  caors::guid guid;
  feature_source source{};
  std::string_view macro;
  std::span<const feature_encoding> domain;
  std::optional<std::uint32_t> default_value{};
};
/** 未确认的消费集合禁止发布。保守集合须由导入方保证覆盖全部可能消费。 */
enum class feature_scope { unknown, exact, conservative };
struct program_definition {
  symbol id;
  std::span<const symbol> offline_features;
  feature_scope scope{};
};
struct pass_definition {
  symbol id, state;
  std::span<const symbol> properties;
  symbol program;
};
struct definition {
  std::span<const symbol> properties;
  std::span<const feature_definition> features;
  std::span<const symbol> states;
  std::span<const pass_definition> passes;
  std::span<const program_definition> programs;
};
} // namespace granit::shader_tools
