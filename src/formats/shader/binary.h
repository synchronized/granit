// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <caors/base/sha256.h>
#include <caors/containers/vector.h>
#include <cstdint>
#include <span>
#include <string_view>

namespace granit::detail::shader_codec {
using bytes = std::span<const std::byte>;
using buffer = caors::vector<std::byte>;

// GRSH 和 GRSL 都按小端编码。空字符串及字符集限制由各自协议决定。
struct reader {
  explicit reader(bytes data) : rest(data) {}
  bytes rest;
  bool ok = true;
  bytes take(std::uint64_t n) {
    if (n > rest.size()) {
      ok = false;
      return {};
    }
    auto part = rest.first(static_cast<std::size_t>(n));
    rest = rest.subspan(part.size());
    return part;
  }
  std::uint32_t u32() {
    auto part = take(4);
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < part.size(); ++i)
      value |= std::to_integer<std::uint32_t>(part[i]) << (8 * i);
    return value;
  }
  std::uint64_t u64() {
    auto lo = u32();
    return lo | (std::uint64_t{u32()} << 32);
  }
  std::string_view raw_text() {
    auto data = take(u32());
    if (data.empty())
      return {};
    return {reinterpret_cast<const char*>(data.data()), data.size()};
  }
  bool done() const { return ok && rest.empty(); }
};

struct writer {
  buffer data;
  void u32(std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
      data.push_back(static_cast<std::byte>((value >> (8 * i)) & 255));
  }
  void u64(std::uint64_t value) {
    u32(static_cast<std::uint32_t>(value));
    u32(static_cast<std::uint32_t>(value >> 32));
  }
  void append(bytes b) { data.insert(data.end(), b.begin(), b.end()); }
  void blob(bytes b) {
    u32(static_cast<std::uint32_t>(b.size()));
    append(b);
  }
  bool required_text(std::string_view s) {
    if (s.empty() || s.size() > UINT32_MAX || s.find(char{}) != s.npos)
      return false;
    text(s);
    return true;
  }
  void text(std::string_view s) { blob(std::as_bytes(std::span(s))); }
};

inline bool matches(bytes body, bytes digest) {
  auto actual = caors::sha256(body);
  return actual.ok() && std::ranges::equal(actual.value(), digest);
}

inline constexpr auto digest_size = caors::sha256_digest{}.size();
inline bool valid_digest(bytes data) {
  return data.size() > digest_size &&
         matches(data.first(data.size() - digest_size), data.last(digest_size));
}
} // namespace granit::detail::shader_codec
