// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/stage.h>

namespace granit::gpu {
/** 目标入口的显式数字 ID 和有符号 32 位特化值。ID 须在 0 到 65535 之间。 */
struct pipeline_constant {
  std::uint32_t id{};
  std::int32_t value{};
  friend bool operator==(pipeline_constant, pipeline_constant) noexcept = default;
};
enum class binding_kind : std::uint8_t {
  uniform_buffer,
  read_only_storage,
  storage_buffer,
  texture_2d,
  sampler
};
/** 显式着色器接口需求。组号对应管线布局数组下标。 */
struct shader_binding {
  std::uint32_t group{};
  std::uint32_t binding{};
  binding_kind kind{};
  shader_stage_flags visibility{};
  std::uint64_t min_size{};
};
} // namespace granit::gpu
