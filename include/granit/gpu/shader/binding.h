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
/** 采样视图维度。单层数组与二维视图具有不同的接口。 */
enum class view_dimension : std::uint8_t { d2, d2_array, cube };
enum class texture_sample_type : std::uint8_t { filterable_float, depth };
enum class sampler_kind : std::uint8_t { ordinary, comparison };
/** 纹理使用维度和采样类型，采样器只使用类别。其余字段保持默认值。 */
struct sampling_layout {
  view_dimension dimension{};
  texture_sample_type sample_type{};
  sampler_kind sampler{};
  friend bool operator==(sampling_layout, sampling_layout) noexcept = default;
};
enum class binding_kind : std::uint8_t {
  uniform_buffer,
  read_only_storage,
  storage_buffer,
  texture,
  sampler
};
/** 显式着色器接口需求。组号对应管线布局数组下标。 */
struct shader_binding {
  std::uint32_t group{};
  std::uint32_t binding{};
  binding_kind kind{};
  shader_stage_flags visibility{};
  std::uint64_t min_size{};
  sampling_layout sampling{};
};
} // namespace granit::gpu
