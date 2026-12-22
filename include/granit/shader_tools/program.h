// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/shader_tools/definition.h>
#include <granit/shader_tools/source.h>

namespace granit::shader_tools {
/** Shader 内的局部键和完整阶段组合。持久化时连同配对来源一起保存。 */
struct program_selection {
  caors::string key;
  caors::vector<entry_ref> entries;
  bool operator==(const program_selection&) const = default;
};
enum class pairing_source { automatic, settings };
enum class import_kind { initial, reimport };
/** 上次成功导入的完整证据。来源变化须显式迁移。 */
struct previous_import {
  pairing_source authority;
  std::span<const program_selection> programs;
};
/** 输入仅借用至 resolve 返回。初次导入不传 previous，重导入必须提供。 */
struct import_request {
  import_kind kind = import_kind::initial;
  pairing_source authority = pairing_source::automatic;
  std::span<const program_selection> settings{};
  std::optional<previous_import> previous{};
  definition rules{};
};

/** 不可变的逻辑定义。副本共享自持有存储，视图在最后一个副本释放时失效。 */
class shader_definition {
  friend class build_session;
  struct storage;
  std::shared_ptr<const storage> data_;
  explicit shader_definition(std::shared_ptr<const storage> data) : data_(std::move(data)) {}

public:
  /** 取出可保存的配对，按键及阶段排序。 */
  std::span<const program_selection> programs() const&;
  std::span<const program_selection> programs() const&& = delete;
  /** 返回可用于 project_variant 的规则视图。 */
  definition rules() const&;
  definition rules() const&& = delete;
  /** 绑定源码修订、来源、组合与规则的摘要，不作为 Program 身份。 */
  caors::sha256_digest revision() const;
  /** 本次验证的配对来源。 */
  pairing_source authority() const;
};
} // namespace granit::shader_tools
