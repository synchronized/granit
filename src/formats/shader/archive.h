// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "codec.h"
#include <algorithm>
#include <caors/base/sha256.h>
#include <granit/gpu/shader/archive.h>
#include <map>
#include <tuple>
#include <vector>

namespace granit::detail::archive {
namespace wire = shader_codec;
using bytes = std::span<const std::byte>;
using buffer = std::vector<std::byte>;
using format = gpu::shader_format;
constexpr std::uint32_t magic = 0x4c535247; // GRSL
constexpr std::uint32_t version = 1;
constexpr std::uint32_t directory_magic = 0x44535247; // GRSD
constexpr std::size_t header_size = 32;
constexpr std::size_t max_records = 65536;
constexpr std::size_t max_text = 4096;
constexpr std::size_t max_key = 65536;
constexpr std::size_t max_directory = 64 * 1024 * 1024;

inline bool text_ok(std::string_view s) {
  if (s.size() > max_text)
    return false;
  // UTF-8 标量，排除 NUL、过长编码、代理项和越界码点。
  unsigned left = 0, low = 128, high = 191;
  for (char ch : s) {
    auto c = static_cast<unsigned char>(ch);
    if (left) {
      if (c < low || c > high)
        return false;
      --left;
      low = 128;
      high = 191;
    } else if (!c)
      return false;
    else if (c < 128)
      continue;
    else if (c < 194 || c > 244)
      return false;
    else {
      left = c < 224 ? 1u : c < 240 ? 2u : 3u;
      if (c == 224)
        low = 160;
      if (c == 237)
        high = 159;
      if (c == 240)
        low = 144;
      if (c == 244)
        high = 143;
    }
  }
  return !left;
}

struct reader {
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
  std::string_view text() {
    auto data = take(u32());
    if (data.empty())
      return {};
    std::string_view s(reinterpret_cast<const char*>(data.data()), data.size());
    if (!text_ok(s))
      ok = false;
    return s;
  }
  bool done() const { return ok && rest.empty(); }
};

inline bool matches(bytes body, bytes digest) {
  auto actual = caors::sha256(body);
  return actual.ok() && std::ranges::equal(actual.value(), digest);
}
inline bool less(gpu::shader_program_key a, gpu::shader_program_key b) {
  auto x = std::tie(a.shader, a.program, a.format), y = std::tie(b.shader, b.program, b.format);
  return x != y ? x < y : std::ranges::lexicographical_compare(a.selection, b.selection);
}

struct stage_ref {
  gpu::shader_stage stage;
  std::uint32_t id;
  std::string_view alias;
  std::string_view entry;
};
struct record {
  gpu::shader_program_key key;
  std::vector<stage_ref> stages;
};
// 非空选择由排序后的 Feature 和各实际阶段的有序泛型实参组成。
inline bool valid_selection(const record& r) {
  if (r.key.selection.empty())
    return true;
  reader in{r.key.selection};
  auto count = in.u32();
  if (count > in.rest.size() / 20)
    return false;
  bool used = count != 0;
  bytes previous;
  for (std::uint32_t i = 0; i < count; ++i) {
    auto guid = in.take(16);
    if (!std::ranges::lexicographical_compare(previous, guid) ||
        std::ranges::all_of(guid, [](auto b) { return b == std::byte{}; }))
      return false;
    previous = guid;
    in.u32();
  }
  for (auto& ref : r.stages) {
    if (wire::stages.decode(in.u32()) != ref.stage)
      return false;
    auto args = in.u32();
    if (args > in.rest.size() / 8)
      return false;
    used |= args != 0;
    for (std::uint32_t i = 0; i < args; ++i) {
      auto tag = in.u32(), value = in.u32();
      if (tag < 1 || tag > 4 || (tag == 1 && value > 5) || (tag == 4 && value > 1))
        return false;
    }
  }
  return used && in.done();
}

inline bool valid_payload(bytes b, format fmt, const stage_ref& ref) {
  reader in{b};
  return in.u32() == wire::magic && in.u32() == wire::version &&
         wire::formats.decode(in.u32()) == fmt && wire::stages.decode(in.u32()) == ref.stage &&
         in.text() == ref.entry && in.ok;
}

inline bool parse(const gpu::shader_library_parts& parts, std::vector<record>& records,
                  std::vector<caors::sha256_digest>* digests = nullptr) {
  if (parts.directory.size() > max_directory || parts.directory.size() < 48)
    return false;
  auto body = parts.directory.first(parts.directory.size() - 32);
  if (!matches(body, parts.directory.last(32)))
    return false;
  reader in{body};
  if (in.u32() != directory_magic || in.u32() != version)
    return false;
  auto count = in.u32(), size = in.u32();
  if (!count || count > max_records || !size || size > 2 * count || size != parts.payloads.size() ||
      size > in.rest.size() / 40)
    return false;
  bytes previous;
  for (std::uint32_t i = 0; i < size; ++i) {
    auto b = parts.payloads[i];
    if (in.u64() != b.size() || b.size() < 52)
      return false;
    auto hash = in.take(32);
    if (!matches(b, hash) || !matches(b.first(b.size() - 32), b.last(32)))
      return false;
    if (i && !(std::ranges::lexicographical_compare(previous, hash) ||
               (std::ranges::equal(previous, hash) &&
                std::ranges::lexicographical_compare(parts.payloads[i - 1], b))))
      return false;
    if (digests)
      std::ranges::copy(hash, digests->emplace_back().begin());
    previous = hash;
  }
  std::vector<bool> referenced(size);
  std::map<std::pair<std::string_view, format>, std::uint32_t> aliases;
  for (std::uint32_t i = 0; i < count; ++i) {
    record r{};
    r.key.shader = in.text();
    r.key.program = in.text();
    auto fmt = wire::formats.decode(in.u32());
    if (!fmt)
      return false;
    r.key.format = *fmt;
    r.key.selection = in.take(in.u32());
    auto n = in.u32();
    if (!in.ok || r.key.shader.empty() || r.key.program.empty() ||
        r.key.selection.size() > max_key || (n != 1 && n != 2) ||
        (!records.empty() && !less(records.back().key, r.key)))
      return false;
    for (std::uint32_t j = 0; j < n; ++j) {
      auto stage = wire::stages.decode(in.u32());
      if (!stage)
        return false;
      stage_ref ref{*stage, in.u32(), in.text(), in.text()};
      if (!in.ok || ref.id >= size || ref.entry.empty() ||
          (j == 1 ? ref.stage != gpu::shader_stage::fragment
                  : ref.stage != gpu::shader_stage::vertex &&
                        !(n == 1 && ref.stage == gpu::shader_stage::compute)) ||
          !valid_payload(parts.payloads[ref.id], *fmt, ref))
        return false;
      if (!ref.alias.empty() &&
          aliases.emplace(std::pair{ref.alias, r.key.format}, ref.id).first->second != ref.id)
        return false;
      referenced[ref.id] = true;
      r.stages.push_back(ref);
    }
    if (!valid_selection(r))
      return false;
    records.push_back(std::move(r));
  }
  return in.done() && std::ranges::all_of(referenced, [](bool b) { return b; });
}

// 文件中的偏移必须紧邻，禁止填充、重叠、别名偏移和尾随字节。
inline bool split(bytes file, gpu::shader_library_parts& parts, std::vector<bytes>& payloads) {
  reader in{file};
  if (in.u32() != magic || in.u32() != version || in.u64() != file.size() ||
      in.u64() != header_size)
    return false;
  parts.directory = in.take(in.u64());
  if (!in.ok || parts.directory.size() > max_directory)
    return false;
  reader dir{parts.directory};
  dir.take(12);
  auto count = dir.u32();
  if (!count || count > max_records * 2 || count > dir.rest.size() / 40)
    return false;
  reader offsets{in.take(8ull * count)};
  for (std::uint32_t i = 0; i < count; ++i) {
    if (offsets.u64() != file.size() - in.rest.size())
      return false;
    auto data = in.take(dir.u64());
    dir.take(32);
    if (!in.ok || !dir.ok || !offsets.ok)
      return false;
    payloads.push_back(data);
  }
  parts.payloads = payloads;
  return in.done();
}
} // namespace granit::detail::archive
