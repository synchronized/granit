// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../shader_codec.h"
#include <algorithm>
#include <bit>
#include <caors/base/sha256.h>
#include <granit/gpu/shader_library.h>
#include <vector>

namespace granit::gpu {
namespace {
namespace wire = granit::detail::shader_codec;
constexpr auto invalid = caors::errc::invalid_argument;

struct reader {
  std::span<const std::byte> bytes;
  bool ok = true;

  std::uint32_t number() {
    if (bytes.size() < 4) {
      ok = false;
      return 0;
    }
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
      value |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
    bytes = bytes.subspan(4);
    return value;
  }
  std::string_view text() {
    auto length = number();
    if (!length || length > bytes.size()) {
      ok = false;
      return {};
    }
    std::string_view value(reinterpret_cast<const char*>(bytes.data()), length);
    bytes = bytes.subspan(length);
    return value;
  }
};

caors::result<shader_artifact> decode(encoded_shader shader, std::vector<std::uint32_t>& words) {
  auto fail = [] { return caors::unexpected{caors::error{invalid}}; };
  constexpr auto size = caors::sha256_digest{}.size();
  if (shader.bytes.size() <= size)
    return fail();
  reader in{shader.bytes.first(shader.bytes.size() - size)};
  auto digest = caors::sha256(in.bytes);
  if (digest.failed() || !std::ranges::equal(digest.value(), shader.bytes.last(size)) ||
      in.number() != wire::magic || in.number() != wire::version)
    return fail();
  auto format = in.number();
  shader_stage stage;
  switch (in.number()) {
  case wire::vertex:
    stage = shader_stage::vertex;
    break;
  case wire::fragment:
    stage = shader_stage::fragment;
    break;
  case wire::compute:
    stage = shader_stage::compute;
    break;
  default:
    return fail();
  }
  auto name = in.text();
  auto resources = in.number();
  if (!in.ok || resources > in.bytes.size() / 20)
    return fail();
  std::vector<shader_binding> bindings;
  std::vector<shader_member> members;
  for (std::uint32_t i = 0; i < resources; ++i) {
    auto group = in.number();
    auto binding = in.number();
    binding_kind kind;
    switch (in.number()) {
    case wire::uniform:
      kind = binding_kind::uniform_buffer;
      break;
    case wire::texture:
      kind = binding_kind::texture_2d;
      break;
    case wire::sampler:
      kind = binding_kind::sampler;
      break;
    case wire::storage:
      kind = binding_kind::storage_buffer;
      break;
    case wire::read_only:
      kind = binding_kind::read_only_storage;
      break;
    default:
      return fail();
    }
    bindings.push_back({group, binding, kind, stage, in.number()});
    auto fields = in.number();
    if (!in.ok || group >= 4 || fields > in.bytes.size() / 25)
      return fail();
    for (std::uint32_t j = 0; j < fields; ++j) {
      members.push_back({in.text(), group, binding, in.number(), in.number(), in.number(),
                         in.number(), in.number()});
      if (!in.ok)
        return fail();
    }
  }
  auto count = in.number();
  if (!in.ok || count > 65536 || count > in.bytes.size() / 17)
    return fail();
  std::vector<reflected_constant> constants;
  for (std::uint32_t i = 0; i < count; ++i) {
    auto parameter = in.text();
    auto id = in.number();
    if (in.number() != wire::int32)
      return fail();
    constants.push_back({parameter, id, std::bit_cast<std::int32_t>(in.number())});
  }
  auto length = in.number();
  if (!in.ok || !length || length != in.bytes.size())
    return fail();
  shader_code code = shader_code::wgsl({});
  if (format == wire::spirv) {
    // 输入可来自任意字节偏移，不能直接借用为对齐的字数组。
    if (length % 4)
      return fail();
    words.reserve(length / 4);
    while (!in.bytes.empty())
      words.push_back(in.number());
    code = shader_code::validated_spirv(words);
  } else if (format == wire::wgsl) {
    code = shader_code::wgsl({reinterpret_cast<const char*>(in.bytes.data()), length});
  } else
    return fail();
  reflected_entry entry{name, stage, bindings, members, constants};
  auto reflection = shader_reflection::create(std::span(&entry, 1));
  if (reflection.failed())
    return caors::unexpected{reflection.error()};
  return shader_artifact{shader.name, code, std::move(reflection).value()};
}
}

caors::result<shader_library>
shader_library::load_encoded(std::span<const encoded_shader> shaders) noexcept {
#if defined(__cpp_exceptions)
  try {
#endif
    std::vector<std::vector<std::uint32_t>> words(shaders.size());
    std::vector<shader_artifact> artifacts;
    for (std::size_t i = 0; i < shaders.size(); ++i) {
      auto item = decode(shaders[i], words[i]);
      if (item.failed())
        return caors::unexpected{item.error()};
      artifacts.push_back(std::move(item).value());
    }
    return load(artifacts);
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
#endif
}
} // namespace granit::gpu
