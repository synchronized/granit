// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "viewer_decoder.h"
#include <bit>
#include <stb_image.h>

namespace viewer_decoder {
namespace {
template <bool File>
caors::result<bg::owned_bytes, std::uint32_t> run(std::span<const std::byte> input,
                                                  std::size_t limit) noexcept {
  if (input.empty())
    return caors::unexpected{1u};
  int w{}, h{};
  unsigned char* raw{};
  if constexpr (File) {
    if (input.back() != std::byte{})
      return caors::unexpected{1u};
    raw = stbi_load(reinterpret_cast<const char*>(input.data()), &w, &h, nullptr, 4);
  } else {
    raw = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(input.data()),
                                static_cast<int>(input.size()), &w, &h, nullptr, 4);
  }
  if (!raw)
    return caors::unexpected{2u};
  caors::unique_ptr<std::byte> data{reinterpret_cast<std::byte*>(raw),
                                    {nullptr, [](void*, void* p) noexcept { stbi_image_free(p); }}};
  const shape dimensions{static_cast<unsigned>(w), static_cast<unsigned>(h)};
  if (!dimensions.valid() || dimensions.size() + sizeof(shape) > limit)
    return caors::unexpected{3u};
  return bg::owned_bytes::adopt(std::move(data), dimensions.size(), dimensions.size(),
                                std::bit_cast<std::array<std::byte, sizeof(shape)>>(dimensions));
}
}
constinit const module::bindings module::implementations =
#if CAORS_PLATFORM_WEB
    module::implement(module::bind<decode>(run<false>));
#else
    module::implement(module::bind<decode>(run<false>), module::bind<file>(run<true>));
#endif
} // namespace viewer_decoder
