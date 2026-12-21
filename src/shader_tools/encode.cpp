// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../formats/shader/codec.h"
#include <granit/shader_tools/artifact.h>

namespace granit::shader_tools {
namespace {
namespace wire = granit::detail::shader_codec;
struct writer {
  std::vector<std::byte> bytes;
  void number(std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
      bytes.push_back(static_cast<std::byte>(value & 255));
      value >>= 8;
    }
  }
  bool text(std::string_view value) {
    if (value.empty() || value.size() > UINT32_MAX || value.find('\0') != value.npos)
      return false;
    number(static_cast<std::uint32_t>(value.size()));
    auto data = std::as_bytes(std::span(value));
    bytes.insert(bytes.end(), data.begin(), data.end());
    return true;
  }
};
}

caors::result<std::vector<std::byte>, diagnostic> encode_stage(const entry_artifact& entry) {
  auto fail = [&] {
    return caors::unexpected{diagnostic{entry.emitted_name, "无效的运行时阶段制品"}};
  };
  const auto& layout = entry.paired_layout ? *entry.paired_layout : entry.layout;
  const auto* words = std::get_if<std::vector<std::uint32_t>>(&entry.code());
  if (layout.entry != entry.emitted_name || layout.execution != entry.source.execution ||
      entry.layout.entry != layout.entry || entry.layout.execution != layout.execution ||
      layout.resources.size() > UINT32_MAX || (words && entry.paired_layout))
    return fail();
  writer out;
  out.number(wire::magic);
  out.number(wire::version);
  out.number(words ? wire::spirv : wire::wgsl);
  switch (layout.execution) {
  case stage::vertex:
    out.number(wire::vertex);
    break;
  case stage::fragment:
    out.number(wire::fragment);
    break;
  case stage::compute:
    out.number(wire::compute);
    break;
  default:
    return fail();
  }
  if (!out.text(layout.entry))
    return fail();
  out.number(static_cast<std::uint32_t>(layout.resources.size()));
  for (const auto& r : layout.resources) {
    if (r.group >= 4 || r.fields.size() > UINT32_MAX)
      return fail();
    out.number(r.group);
    out.number(r.binding);
    switch (r.kind) {
    case gpu::binding_kind::uniform_buffer:
      out.number(wire::uniform);
      break;
    case gpu::binding_kind::texture_2d:
      out.number(wire::texture);
      break;
    case gpu::binding_kind::sampler:
      out.number(wire::sampler);
      break;
    case gpu::binding_kind::storage_buffer:
      out.number(wire::storage);
      break;
    case gpu::binding_kind::read_only_storage:
      out.number(wire::read_only);
      break;
    default:
      return fail();
    }
    out.number(r.min_size);
    out.number(static_cast<std::uint32_t>(r.fields.size()));
    for (const auto& f : r.fields) {
      if (!out.text(f.name) || f.lanes < 1 || f.lanes > 4)
        return fail();
      out.number(f.offset);
      out.number(f.element_size());
      out.number(f.alignment());
      out.number(f.stride);
      out.number(f.count);
    }
  }
  if (entry.constants.size() > 65536 ||
      (layout.execution == stage::compute && !entry.constants.empty()))
    return fail();
  out.number(static_cast<std::uint32_t>(entry.constants.size()));
  for (std::size_t i = 0; i < entry.constants.size(); ++i) {
    auto c = entry.constants[i].view();
    if (c.id > 65535 || !out.text(c.name))
      return fail();
    for (std::size_t j = 0; j < i; ++j)
      if (entry.constants[j].id == c.id || entry.constants[j].name == c.name)
        return fail();
    out.number(c.id);
    out.number(wire::int32);
    out.number(static_cast<std::uint32_t>(c.default_value));
  }
  if (words) {
    if (words->size() < 5 || words->front() != 0x07230203u || words->size() > UINT32_MAX / 4)
      return fail();
    out.number(static_cast<std::uint32_t>(words->size() * 4));
    for (auto word : *words)
      out.number(word);
  } else if (auto* text = std::get_if<std::string>(&entry.code()); !text || !out.text(*text))
    return fail();
  auto digest = caors::sha256(out.bytes);
  if (digest.failed())
    return fail();
  out.bytes.insert(out.bytes.end(), digest.value().begin(), digest.value().end());
  return std::move(out.bytes);
}
} // namespace granit::shader_tools
