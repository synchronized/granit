// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "pipeline/bindings.h"
#include <algorithm>
#include <bit>
#include <deque>
#include <granit/gpu/shader_library.h>

namespace granit::gpu {
namespace detail {
// 制品须预先通过目标环境验证。这里拦截截断、错误封装和缺失必要指令。
bool valid_module(shader_code shader) noexcept {
  if (!shader.count() || !shader.data())
    return false;
  if (shader.format() == shader_format::wgsl) {
    std::string_view text(static_cast<const char*>(shader.data()),
                          static_cast<std::size_t>(shader.count()));
    return text.find(char{}) == text.npos;
  }
  auto words = std::span(static_cast<const std::uint32_t*>(shader.data()),
                         static_cast<std::size_t>(shader.count()));
  if (words.size() < 5 || words[0] != 0x07230203u || words[1] < 0x10000u || words[1] > 0x10600u ||
      (words[1] & 255u) || !words[3] || words[4])
    return false;
  bool capability = false, memory = false, entry = false, function = false;
  for (auto rest = words.subspan(5); !rest.empty();) {
    const auto n = rest.front() >> 16;
    if (!n || n > rest.size())
      return false;
    switch (rest.front() & 0xffffu) {
    case 17:
      if (n != 2)
        return false;
      capability |= rest[1] == 1;
      break;
    case 14:
      if (n != 3 || memory)
        return false;
      memory = true;
      break;
    case 15:
      if (n < 4 || !rest[2] || rest[2] >= words[3])
        return false;
      entry = true;
      break;
    case 54:
      if (n != 5 || function)
        return false;
      function = true;
      break;
    case 56:
      if (n != 1 || !function)
        return false;
      function = false;
      break;
    }
    rest = rest.subspan(n);
  }
  return capability && memory && entry && !function && words.back() == 0x10038u;
}
}

namespace {
bool valid_name(std::string_view name) { return !name.empty() && name.find(char{}) == name.npos; }
bool valid_entry(const reflected_entry& entry) {
  if (!valid_name(entry.name) ||
      (entry.stage != shader_stage::vertex && entry.stage != shader_stage::fragment &&
       entry.stage != shader_stage::compute))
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
    if (b.visibility != entry.stage || b.kind > binding_kind::sampler ||
        (b.kind >= binding_kind::texture_2d && b.min_size))
      return false;
    for (auto& prior : entry.bindings.first(i))
      if (prior.group == b.group && prior.binding == b.binding)
        return false;
  }
  for (std::size_t i = 0; i < entry.members.size(); ++i) {
    auto& m = entry.members[i];
    auto binding = std::ranges::find_if(
        entry.bindings, [&](auto& b) { return b.group == m.group && b.binding == m.binding; });
    if (binding == entry.bindings.end() || binding->kind >= binding_kind::texture_2d ||
        !valid_name(m.name) || !m.size || !std::has_single_bit(m.alignment) ||
        m.offset % m.alignment || m.offset > binding->min_size ||
        m.size > binding->min_size - m.offset)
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
    std::vector<shader_binding> bindings;
    std::vector<shader_member> members;
    std::vector<reflected_constant> constants;
  };
  std::deque<std::string> names;
  std::deque<interface> interfaces;
  std::vector<reflected_entry> entries;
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

struct shader_library::storage {
  std::deque<std::string> names;
  std::deque<detail::module_source> sources;
  std::vector<shader_artifact> items;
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

const shader_artifact* shader_library::find(std::string_view name,
                                            shader_format format) const noexcept {
  if (data_)
    for (auto& item : data_->items)
      if (item.name == name && item.code.format() == format)
        return &item;
  return nullptr;
}
} // namespace granit::gpu
