// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "decode.h"
#include "../../formats/shader/stage.h"

namespace granit::gpu {
caors::result<detail::decoded_stage> detail::decode_stage_body(std::span<const std::byte> body) {
  auto stage = granit::detail::shader_codec::parse_stage(body);
  const auto* ops = stage ? find_shader_ops(stage->format) : nullptr;
  if (!ops)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  auto source = ops->decode(stage->code);
  if (source.failed())
    return caors::unexpected{source.error()};
  auto entry = stage->reflection();
  auto reflection = shader_reflection::create(std::span(&entry, 1));
  if (reflection.failed())
    return caors::unexpected{reflection.error()};
  return decoded_stage{std::move(source).value(), std::move(reflection).value()};
}
} // namespace granit::gpu
