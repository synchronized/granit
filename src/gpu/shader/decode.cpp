// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "decode.h"
#include "../../formats/shader/stage.h"
#include "../../shared/reflected_entry.h"
#include "backends/device_backend.h"

namespace granit::gpu {
caors::result<detail::decoded_stage> detail::decode_stage_body(std::span<const std::byte> body) {
  auto stage = granit::detail::shader_codec::parse_stage(body);
  const auto* ops = stage ? find_shader_ops(stage->format) : nullptr;
  if (!ops)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  if (ops->format != target_shader_ops().format) {
    if (!ops->validate_bytes(stage->code) || !valid_entry(stage->reflection()))
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
    return decoded_stage{ops->format, {}, {}};
  }
  auto source = ops->decode(stage->code);
  if (source.failed())
    return caors::unexpected{source.error()};
  auto entry = stage->reflection();
  auto reflection = shader_reflection::create(std::span(&entry, 1));
  if (reflection.failed())
    return caors::unexpected{reflection.error()};
  return decoded_stage{ops->format, std::move(source).value(), std::move(reflection).value()};
}
} // namespace granit::gpu
