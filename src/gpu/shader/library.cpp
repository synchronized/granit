// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../formats/shader/archive.h"
#include "backends/device_backend.h"
#include "decode.h"
#include "interface.h"
#include "module_source.h"
#include <algorithm>
#include <bit>
#include <caors/containers/deque.h>
#include <caors/containers/map.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/gpu/shader_library.h>
#include <string>

namespace granit::gpu {
namespace {
bool valid_name(std::string_view name) { return !name.empty() && name.find(char{}) == name.npos; }
bool valid_entry(const reflected_entry& entry) {
  if (!valid_name(entry.name) ||
      std::ranges::find(detail::stages, entry.stage) == detail::stages.end())
    return false;
  if (entry.constants.size() > 65536 ||
      (entry.stage == shader_stage::compute && !entry.constants.empty()))
    return false;
  for (std::size_t i = 0; i < entry.constants.size(); ++i) {
    auto& c = entry.constants[i];
    if (!valid_name(c.name) || c.id > 65535)
      return false;
    for (auto& prior : entry.constants.first(i))
      if (prior.name == c.name || prior.id == c.id)
        return false;
  }
  for (std::size_t i = 0; i < entry.bindings.size(); ++i) {
    auto& b = entry.bindings[i];
    if (b.visibility != entry.stage || !detail::valid_binding(b.kind) ||
        !detail::valid_sampling(b.kind, b.sampling) ||
        (!detail::buffer_binding(b.kind) && b.min_size))
      return false;
    for (auto& prior : entry.bindings.first(i))
      if (prior.group == b.group && prior.binding == b.binding)
        return false;
  }
  for (std::size_t i = 0; i < entry.members.size(); ++i) {
    auto& m = entry.members[i];
    auto binding = std::ranges::find_if(
        entry.bindings, [&](auto& b) { return b.group == m.group && b.binding == m.binding; });
    if (binding == entry.bindings.end() || !detail::buffer_binding(binding->kind) ||
        !valid_name(m.name) || !m.size || !std::has_single_bit(m.alignment) ||
        m.offset % m.alignment || m.offset > binding->min_size ||
        m.size > binding->min_size - m.offset)
      return false;
    if (m.matrix != matrix_layout{} &&
        (!m.matrix.valid() || binding->kind != binding_kind::uniform_buffer || !m.count ||
         m.alignment != 16 || m.size != m.matrix.dimension * m.matrix.stride))
      return false;
    // 用剩余容量除以步长，避免数组末端计算溢出。
    if (!m.count) {
      if (entry.stage != shader_stage::compute || binding->kind != binding_kind::storage_buffer ||
          m.offset || m.stride != m.size || m.alignment != m.size ||
          (m.size != 4 && m.size != 8 && m.size != 16))
        return false;
    } else if ((m.count > 1 || m.stride) &&
               (m.stride < m.size || m.stride % m.alignment ||
                m.count - 1 > (binding->min_size - m.offset - m.size) / m.stride))
      return false;
    for (auto& prior : entry.members.first(i)) {
      if (prior.group != m.group || prior.binding != m.binding)
        continue;
      auto end = [](auto& field) {
        return field.offset + (field.count - 1) * field.stride + field.size;
      };
      if (!prior.count || !m.count || prior.name == m.name ||
          (m.offset < end(prior) && prior.offset < end(m)))
        return false;
    }
  }
  return true;
}
constexpr auto invalid = caors::errc::invalid_argument;
}

struct shader_reflection::storage {
  struct interface {
    caors::vector<shader_binding> bindings;
    caors::vector<shader_member> members;
    caors::vector<reflected_constant> constants;
  };
  caors::deque<caors::string> names;
  caors::deque<interface> interfaces;
  caors::vector<reflected_entry> entries;
};

caors::result<shader_reflection>
shader_reflection::create(std::span<const reflected_entry> entries) noexcept {
  if (entries.empty())
    return caors::unexpected{caors::error{invalid}};
#if defined(__cpp_exceptions)
  try {
#endif
    auto data = std::make_shared<storage>();
    for (auto& entry : entries) {
      if (!valid_entry(entry) || std::ranges::any_of(data->entries, [&](auto& e) {
            return e.stage == entry.stage && e.name == entry.name;
          }))
        return caors::unexpected{caors::error{invalid}};
      auto& info = data->interfaces.emplace_back();
      for (auto& binding : entry.bindings)
        info.bindings.push_back(binding);
      for (auto member : entry.members) {
        member.name = data->names.emplace_back(member.name);
        info.members.push_back(member);
      }
      for (auto c : entry.constants) {
        c.name = data->names.emplace_back(c.name);
        info.constants.push_back(c);
      }
      data->entries.push_back({data->names.emplace_back(entry.name), entry.stage, info.bindings,
                               info.members, info.constants});
    }
    shader_reflection result;
    result.data_ = std::move(data);
    return result;
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
#endif
}

std::span<const reflected_entry> shader_reflection::entries() const noexcept {
  if (!data_)
    return {};
  return data_->entries;
}
const reflected_entry* shader_reflection::find(std::string_view name,
                                               shader_stage stage) const noexcept {
  for (auto& entry : entries())
    if (entry.name == name && entry.stage == stage)
      return &entry;
  return nullptr;
}
shader_format target_shader_format() noexcept { return detail::shader_target(); }

namespace ar = granit::detail::archive;
struct shader_library::storage {
  ar::buffer directory;
  caors::vector<std::pair<shader_program_key, shader_program::stages>> programs;
  caors::map<std::pair<std::string_view, shader_format>, shader_artifact> aliases;
  caors::deque<caors::string> names;
  caors::deque<detail::module_source> sources;
  caors::vector<shader_artifact> items;
};

caors::result<shader_library>
shader_library::load(std::span<const shader_artifact> artifacts) noexcept {
  if (artifacts.empty())
    return caors::unexpected{caors::error{invalid}};
#if defined(__cpp_exceptions)
  try {
#endif
    auto data = std::make_shared<storage>();
    for (auto& artifact : artifacts) {
      if (!valid_name(artifact.name) || artifact.reflection.entries().empty() ||
          !detail::valid_module(artifact.code) || std::ranges::any_of(data->items, [&](auto& item) {
            return item.name == artifact.name && item.code.format() == artifact.code.format();
          }))
        return caors::unexpected{caors::error{invalid}};
      auto& code = data->sources.emplace_back(artifact.code);
      data->items.push_back(
          {data->names.emplace_back(artifact.name), code.view(), artifact.reflection});
    }
    shader_library result;
    result.data_ = std::move(data);
    return result;
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
#endif
}

caors::result<shader_library>
shader_library::load_archive(std::span<const std::byte> file) noexcept {
#if defined(__cpp_exceptions)
  try {
#endif
    shader_library_parts parts;
    caors::vector<ar::bytes> payloads;
    if (!ar::split(file, parts, payloads))
      return caors::unexpected{caors::error{invalid}};
    return load_parts(parts);
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
#endif
}

caors::result<shader_library>
shader_library::load_parts(const shader_library_parts& parts) noexcept {
#if defined(__cpp_exceptions)
  try {
#endif
    auto fail = [] { return caors::unexpected{caors::error{invalid}}; };
    if (parts.directory.size() > ar::max_directory || parts.payloads.size() > 2 * ar::max_records)
      return fail();
    auto data = std::make_shared<storage>();
    // 目录中的名称和选择键借用快照自身的字节，阶段只解码一次。
    data->directory.assign(parts.directory.begin(), parts.directory.end());
    caors::vector<ar::record> records;
    if (!ar::parse({data->directory, parts.payloads}, records))
      return fail();
    data->items.reserve(parts.payloads.size());
    for (auto bytes : parts.payloads) {
      detail::decode_storage scratch;
      // parse 已校验目录中的分块摘要和 GRSH 自身的摘要。
      auto body = bytes.first(bytes.size() - ar::wire::digest_size);
      auto item = detail::decode_stage_body({{}, body}, scratch);
      if (item.failed())
        return caors::unexpected{item.error()};
      auto& artifact = item.value();
      if (!detail::valid_module(artifact.code))
        return fail();
      auto& code = data->sources.emplace_back(artifact.code);
      data->items.push_back({{}, code.view(), artifact.reflection});
    }
    for (const auto& record : records) {
      shader_program::stages program;
      for (auto& ref : record.stages) {
        auto* item = &data->items[ref.id];
        if (!ref.alias.empty()) {
          auto key = std::pair{ref.alias, record.key.format};
          item = &data->aliases
                      .try_emplace(key, shader_artifact{ref.alias, item->code, item->reflection})
                      .first->second;
        }
        if (ref.stage == shader_stage::vertex)
          program.vertex = item;
        else if (ref.stage == shader_stage::fragment)
          program.fragment = item;
        else if (ref.stage == shader_stage::compute)
          program.compute = item;
        else
          return fail();
      }
      data->programs.emplace_back(record.key, program);
    }
    shader_library library;
    library.data_ = std::move(data);
    return library;
#if defined(__cpp_exceptions)
  } catch (...) {
    return caors::unexpected{caors::error{caors::errc::out_of_memory}};
  }
#endif
}

bool shader_library::has_programs() const noexcept { return data_ && !data_->programs.empty(); }

shader_program shader_library::find_program(shader_program_key key) const noexcept {
  if (!data_)
    return {};
  auto& programs = data_->programs;
  auto it = std::lower_bound(programs.begin(), programs.end(), key,
                             [](const auto& item, auto k) { return ar::less(item.first, k); });
  if (it == programs.end() || ar::less(key, it->first))
    return {};
  // 共享已有控制块，目录在发布后不再移动。
  return shader_program({data_, &it->second});
}

const shader_artifact* shader_library::find(std::string_view name,
                                            shader_format format) const noexcept {
  if (data_ && !data_->programs.empty()) {
    auto it = data_->aliases.find({name, format});
    return it == data_->aliases.end() ? nullptr : &it->second;
  }
  if (data_)
    for (auto& item : data_->items)
      if (item.name == name && item.code.format() == format)
        return &item;
  return nullptr;
}
} // namespace granit::gpu
