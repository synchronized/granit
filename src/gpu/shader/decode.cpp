// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "decode.h"
#include "../../formats/shader/binary.h"
#include "../../formats/shader/codec.h"
#include "backend.h"
#include <algorithm>
#include <bit>
#include <caors/base/sha256.h>
#include <caors/containers/vector.h>
#include <granit/gpu/shader_library.h>

namespace granit::gpu {
namespace {
namespace wire = granit::detail::shader_codec;
constexpr auto invalid = caors::errc::invalid_argument;

struct reader : wire::reader {
  using wire::reader::reader;
  std::string_view text() {
    auto value = raw_text();
    if (value.empty())
      ok = false;
    return value;
  }
};

}

caors::result<detail::decoded_stage> detail::decode_stage_body(std::span<const std::byte> body) {
  auto fail = [] { return caors::unexpected{caors::error{invalid}}; };
  reader in{body};
  auto magic = in.u32();
  auto version = in.u32();
  if (magic != wire::magic || !wire::supported_version(version))
    return fail();
  auto format = wire::formats.decode(in.u32());
  auto stage = wire::stages.decode(in.u32());
  if (!format || !stage)
    return fail();
  auto name = in.text();
  auto resources = in.u32();
  if (!in.ok || resources > in.rest.size() / 20)
    return fail();
  caors::vector<shader_binding> bindings;
  caors::vector<shader_member> members;
  for (std::uint32_t i = 0; i < resources; ++i) {
    auto group = in.u32();
    auto binding = in.u32();
    auto kind = wire::bindings.decode(in.u32());
    if (!kind)
      return fail();
    bindings.push_back({group, binding, *kind, *stage, in.u32()});
    if (version >= wire::sampling_version) {
      auto sampling = wire::sampling.decode(in.u32());
      if (!sampling)
        return fail();
      bindings.back().sampling = *sampling;
    }
    auto fields = in.u32();
    if (!in.ok || group >= 4 || fields > in.rest.size() / 25)
      return fail();
    for (std::uint32_t j = 0; j < fields; ++j) {
      members.push_back(
          {in.text(), group, binding, in.u32(), in.u32(), in.u32(), in.u32(), in.u32()});
      if (version >= wire::matrix_version) {
        auto& m = members.back().matrix;
        m.dimension = in.u32();
        m.stride = in.u32();
        auto order = in.u32();
        if (order > 2)
          return fail();
        m.major = order == 0   ? matrix_major::none
                  : order == 1 ? matrix_major::rows
                               : matrix_major::columns;
      }
      if (version >= wire::typed_version) {
        auto scalar = wire::scalars.decode(in.u32());
        if (!scalar)
          return fail();
        members.back().scalar = *scalar;
        members.back().lanes = in.u32();
      }
      if (!in.ok)
        return fail();
    }
  }
  auto count = in.u32();
  if (!in.ok || count > 65536 || count > in.rest.size() / 17)
    return fail();
  caors::vector<reflected_constant> constants;
  for (std::uint32_t i = 0; i < count; ++i) {
    auto parameter = in.text();
    auto id = in.u32();
    if (in.u32() != wire::int32)
      return fail();
    constants.push_back({parameter, id, std::bit_cast<std::int32_t>(in.u32())});
  }
  auto length = in.u32();
  if (!in.ok || !length || length != in.rest.size())
    return fail();
  const auto* ops = find_shader_ops(*format);
  if (!ops)
    return fail();
  auto source = ops->decode(in.rest);
  if (source.failed())
    return caors::unexpected{source.error()};
  reflected_entry entry{name, *stage, bindings, members, constants};
  auto reflection = shader_reflection::create(std::span(&entry, 1));
  if (reflection.failed())
    return caors::unexpected{reflection.error()};
  return decoded_stage{std::move(source).value(), std::move(reflection).value()};
}
} // namespace granit::gpu
