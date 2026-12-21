// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "module_source.h"
#include <exception>

namespace granit::gpu::detail {
namespace {
template <class F, class Invalid>
decltype(auto) dispatch(shader_format format, F fn, Invalid invalid) {
  switch (format) {
  case shader_format::spirv:
    return fn.template operator()<shader_backend<shader_format::spirv>>();
  case shader_format::wgsl:
    return fn.template operator()<shader_backend<shader_format::wgsl>>();
  default:
    return invalid();
  }
}
}

shader_code decode_payload(shader_format format, std::span<const std::byte> bytes,
                           decode_storage& scratch) {
  return dispatch(
      format, [&]<class Backend>() { return Backend::decode(bytes, scratch); },
      [] { return shader_code{}; });
}

bool valid_module(shader_code code) noexcept {
  if (!code.count() || !code.data())
    return false;
  return dispatch(
      code.format(), [&]<class Backend>() { return Backend::validate(code); },
      [] { return false; });
}

// 仅复制已通过 valid_module 的代码。
module_source::storage module_source::copy(shader_code code) {
  return dispatch(
      code.format(), [&]<class Backend>() -> storage { return Backend(code); },
      []() -> storage { std::terminate(); });
}
} // namespace granit::gpu::detail
