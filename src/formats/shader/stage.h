// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "binary.h"
#include "codec.h"
#include <bit>

namespace granit::detail::shader_codec {
// 目录已验证摘要。字符串和目标代码借用 GRSH 正文，数组由解析结果持有。
struct stage_data {
  gpu::shader_format format{};
  gpu::shader_stage execution{};
  std::string_view name;
  bytes code;
  caors::vector<gpu::shader_binding> bindings;
  caors::vector<gpu::shader_member> members;
  caors::vector<gpu::reflected_constant> constants;

  gpu::reflected_entry reflection() const& noexcept {
    return {name, execution, bindings, members, constants};
  }
};

inline std::optional<stage_data> parse_stage(bytes body) {
  namespace wire = granit::detail::shader_codec;
  using gpu::matrix_major;
  struct stage_reader : reader {
    using reader::reader;
    std::string_view text() {
      auto value = raw_text();
      if (value.empty())
        ok = false;
      return value;
    }
  };
  stage_data result;
  stage_reader in{body};
  auto file_magic = in.u32();
  auto file_version = in.u32();
  if (file_magic != wire::magic || !wire::supported_version(file_version))
    return std::nullopt;
  auto format = wire::formats.decode(in.u32());
  auto stage = wire::stages.decode(in.u32());
  if (!format || !stage)
    return std::nullopt;
  auto name = in.text();
  auto resources = in.u32();
  if (!in.ok || resources > in.rest.size() / 20)
    return std::nullopt;
  auto& members = result.members;
  for (std::uint32_t i = 0; i < resources; ++i) {
    auto group = in.u32();
    auto binding = in.u32();
    auto kind = wire::bindings.decode(in.u32());
    if (!kind)
      return std::nullopt;
    result.bindings.push_back({group, binding, *kind, *stage, in.u32()});
    if (file_version >= wire::sampling_version) {
      auto sample_type = wire::sampling.decode(in.u32());
      if (!sample_type)
        return std::nullopt;
      result.bindings.back().sampling = *sample_type;
    }
    auto fields = in.u32();
    if (!in.ok || group >= 4 || fields > in.rest.size() / 25)
      return std::nullopt;
    for (std::uint32_t j = 0; j < fields; ++j) {
      members.push_back(
          {in.text(), group, binding, in.u32(), in.u32(), in.u32(), in.u32(), in.u32()});
      if (file_version >= wire::matrix_version) {
        auto& m = members.back().matrix;
        m.dimension = in.u32();
        m.stride = in.u32();
        auto order = in.u32();
        if (order > 2)
          return std::nullopt;
        m.major = order == 0   ? matrix_major::none
                  : order == 1 ? matrix_major::rows
                               : matrix_major::columns;
      }
      if (file_version >= wire::typed_version) {
        auto scalar = wire::scalars.decode(in.u32());
        if (!scalar)
          return std::nullopt;
        members.back().scalar = *scalar;
        members.back().lanes = in.u32();
      }
      if (!in.ok)
        return std::nullopt;
    }
  }
  auto count = in.u32();
  if (!in.ok || count > 65536 || count > in.rest.size() / 17)
    return std::nullopt;
  auto& constants = result.constants;
  for (std::uint32_t i = 0; i < count; ++i) {
    auto parameter = in.text();
    auto id = in.u32();
    if (in.u32() != wire::int32)
      return std::nullopt;
    constants.push_back({parameter, id, std::bit_cast<std::int32_t>(in.u32())});
  }
  auto length = in.u32();
  if (!in.ok || !length || length != in.rest.size())
    return std::nullopt;
  result.format = *format;
  result.execution = *stage;
  result.name = name;
  result.code = in.rest;
  return result;
}
} // namespace granit::detail::shader_codec
