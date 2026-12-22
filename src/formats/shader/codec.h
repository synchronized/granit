// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <granit/gpu/shader/format.h>
#include <granit/gpu/shader/reflection.h>
#include <optional>

namespace granit::detail::shader_codec {
// 单阶段小端格式。编号与宿主和 GPU 的枚举布局独立。末尾为前面所有字节的 SHA-256。
inline constexpr std::uint32_t magic = 0x48535247; // GRSH
inline constexpr std::uint32_t version = 2;
inline constexpr std::uint32_t matrix_version = 3;
inline constexpr std::uint32_t sampling_version = 4;
inline constexpr std::uint32_t typed_version = 5;
constexpr bool supported_version(std::uint32_t v) {
  return v == version || v == matrix_version || v == sampling_version || v == typed_version;
}
enum constant_type : std::uint32_t { int32 = 1 };

// GRSH v2 和 GRSL v1 共用这些编号。下标加一即文件编号，不能按枚举顺序重排。
// 零保留给无效输入。解码前按完整的 32 位编号检查范围，避免窄化后误接收。
template <typename T, std::size_t N> struct code_table {
  std::array<T, N> values;

  constexpr std::uint32_t encode(T value) const noexcept {
    for (std::uint32_t i = 0; i < N; ++i)
      if (values[i] == value)
        return i + 1;
    return 0;
  }

  constexpr std::optional<T> decode(std::uint32_t id) const noexcept {
    if (!id || id > N)
      return std::nullopt;
    return values[id - 1];
  }
};

// v4 为每个资源追加一个编号。保留旧阶段的默认采样语义。
inline constexpr code_table scalars{
    std::array{gpu::scalar_kind::float32, gpu::scalar_kind::int32, gpu::scalar_kind::uint32}};
inline constexpr code_table sampling{
    std::array{gpu::sampling_layout{}, gpu::sampling_layout{gpu::view_dimension::d2_array},
               gpu::sampling_layout{gpu::view_dimension::cube},
               gpu::sampling_layout{.sample_type = gpu::texture_sample_type::depth},
               gpu::sampling_layout{.sampler = gpu::sampler_kind::comparison}}};
inline constexpr code_table formats{
    std::array{gpu::shader_format::spirv, gpu::shader_format::wgsl}};
inline constexpr code_table stages{
    std::array{gpu::shader_stage::vertex, gpu::shader_stage::fragment, gpu::shader_stage::compute}};
inline constexpr code_table bindings{std::array{
    gpu::binding_kind::uniform_buffer, gpu::binding_kind::texture, gpu::binding_kind::sampler,
    gpu::binding_kind::storage_buffer, gpu::binding_kind::read_only_storage}};
} // namespace granit::detail::shader_codec
