// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "layout.h"
#include "../shared/reflected_entry.h"
#include "../shared/vector_checks.h"
#include <cstring>
#include <utility>

namespace granit::rendering {
using enum material_issue;
namespace detail {
static_assert(sizeof(caors::vec2) == 8 && sizeof(caors::vec3) == 12 && sizeof(caors::vec4) == 16);
static_assert(std::is_trivially_copyable_v<caors::vec2> &&
              std::is_trivially_copyable_v<caors::vec3> &&
              std::is_trivially_copyable_v<caors::vec4>);
using gpu::detail::valid_name;
template <class T>
constexpr bool matrix_value = std::is_same_v<T, caors::mat3> || std::is_same_v<T, caors::mat4>;

bool finite(const parameter_value& v) {
  if (v.valueless_by_exception())
    return false;
  auto matrix_finite = [](const auto& m) {
    for (int i = 0; i < m.length(); ++i)
      if (!detail::finite_components(m[i]))
        return false;
    return true;
  };
  return std::visit(
      [&]<class T>(const T& x) {
        if constexpr (matrix_array<T>)
          return !x.empty() && std::ranges::all_of(x, matrix_finite);
        else if constexpr (matrix_value<T>)
          return matrix_finite(x);
        else if constexpr (std::is_arithmetic_v<T>)
          return std::isfinite(x);
        else
          return detail::finite_components(x);
      },
      v);
}
bool same_type(const parameter_value& a, const parameter_value& b) {
  if (a.valueless_by_exception() || a.index() != b.index())
    return false;
  return std::visit(
      [&]<class T>(const T& x) {
        if constexpr (matrix_array<T>)
          return x.size() == std::get<T>(b).size();
        return true;
      },
      a);
}
static bool matches_layout(const gpu::shader_member& f, const parameter_value& value) {
  auto expected = std::holds_alternative<std::int32_t>(value)    ? gpu::scalar_kind::int32
                  : std::holds_alternative<std::uint32_t>(value) ? gpu::scalar_kind::uint32
                                                                 : gpu::scalar_kind::float32;
  if (f.scalar != gpu::scalar_kind::unknown && f.scalar != expected)
    return false;
  return std::visit(
      [&]<class T>(const T& x) {
        if constexpr (matrix_array<T>)
          return std::cmp_equal(f.matrix.dimension, T::value_type::length()) && f.stride &&
                 f.count == x.size();
        else if constexpr (matrix_value<T>)
          return std::cmp_equal(f.matrix.dimension, T::length()) && !f.stride && f.count == 1;
        else {
          constexpr auto align = sizeof(T) == 12 ? 16u : sizeof(T);
          return !f.matrix.dimension && f.count == 1 && f.size == sizeof(T) &&
                 f.offset % align == 0 && f.alignment >= align;
        }
      },
      value);
}
void pack_field(std::byte* dst, const gpu::shader_member& f, const parameter_value& value) {
  auto matrix = [&](const auto& m, std::size_t index) {
    for (int i = 0; i < m.length(); ++i)
      for (int j = 0; j < m.length(); ++j) {
        float element = f.matrix.major == gpu::matrix_major::rows ? m[j][i] : m[i][j];
        std::memcpy(dst + index * f.stride + static_cast<unsigned>(i) * f.matrix.stride +
                        static_cast<unsigned>(j) * sizeof(float),
                    &element, sizeof(float));
      }
  };
  std::visit(
      [&]<class T>(const T& x) {
        if constexpr (matrix_array<T>) {
          for (std::size_t i = 0; i < x.size(); ++i)
            matrix(x[i], i);
        } else if constexpr (matrix_value<T>)
          matrix(x, 0);
        else
          std::memcpy(dst, &x, sizeof x);
      },
      value);
}
std::size_t locate(std::span<const parameter_desc> params, parameter_id id) {
  auto it = std::ranges::find(params, id, &parameter_desc::id);
  return static_cast<std::size_t>(it - params.begin());
}
std::optional<layout_error> layout_data::initialize(gpu::shader_format format,
                                                    const gpu::reflected_entry& entry,
                                                    material_layout_desc desc, bool strict) {
  auto& [family_name, input_parameters, input_resources, input_alpha, input_group, input_binding] =
      desc;
  parameter_id id{};
  std::string_view name{};
  auto location = input_binding;
  auto fail = [&](material_issue issue) {
    return layout_error{issue, format, input_group, location, id, caors::string(name)};
  };
  if (!valid_name(family_name) || input_parameters.empty() ||
      (format != gpu::shader_format::spirv && format != gpu::shader_format::wgsl) ||
      entry.stage != gpu::shader_stage::fragment || !gpu::detail::valid_entry(entry))
    return fail(invalid_definition);
  family = family_name;
  target = format;
  if (std::ranges::count(entry.members, input_group, &gpu::shader_member::group) !=
      static_cast<std::ptrdiff_t>(input_parameters.size()))
    return fail(incompatible);
  this->group = input_group;
  this->binding = input_binding;
  for (auto& b : entry.bindings) {
    if (b.group != input_group)
      continue;
    if (b.binding == input_binding) {
      if (b.kind != gpu::binding_kind::uniform_buffer || !b.min_size || b.min_size % 4 ||
          b.min_size > SIZE_MAX)
        return fail(incompatible);
      this->bytes = static_cast<std::size_t>(b.min_size);
    } else if (b.kind != gpu::binding_kind::texture && b.kind != gpu::binding_kind::sampler)
      return fail(incompatible);
  }
  if (!this->bytes)
    return fail(incompatible);
  for (auto p : input_parameters) {
    id = p.id;
    name = p.member;
    if (!p.id || !valid_name(p.name) || !finite(p.initial) ||
        std::ranges::any_of(this->parameters, [&](auto& prev) {
          return prev.id == p.id || prev.name == p.name || prev.member == p.member;
        }))
      return fail(invalid_parameter);
    auto input_fields = entry.members;
    auto f = std::ranges::find_if(input_fields, [&](const auto& field) {
      return field.group == input_group && field.name == p.member;
    });
    if (f != input_fields.end() && strict && f->scalar == gpu::scalar_kind::unknown)
      return fail(missing_type);
    if (f == input_fields.end() || f->binding != input_binding || !matches_layout(*f, p.initial))
      return fail(incompatible);
    p.name = this->names.emplace_back(p.name);
    p.member = this->names.emplace_back(f->name);
    auto owned = *f;
    owned.name = p.member;
    this->parameters.push_back(p);
    this->fields.push_back(owned);
  }
  // 每个实际采样槽恰好一个来源，一个逻辑参数可展开到多个槽。
  const auto bindings = entry.bindings;
  caors::vector<bool> mapped(bindings.size());
  std::size_t targets = 0;
  for (const auto& r : input_resources) {
    id = r.id;
    name = r.name;
    if (!r.id || !valid_name(r.name) || r.bindings.empty() ||
        (r.kind != gpu::binding_kind::texture && r.kind != gpu::binding_kind::sampler) ||
        std::ranges::any_of(input_parameters,
                            [&](auto& f) { return f.id == r.id || f.name == r.name; }) ||
        std::ranges::any_of(this->resources,
                            [&](auto& f) { return f.id == r.id || f.name == r.name; }))
      return fail(invalid_parameter);
    for (auto slot : r.bindings) {
      location = slot;
      auto b = std::ranges::find_if(bindings, [&](const auto& field) {
        return field.group == input_group && field.binding == slot;
      });
      auto index = static_cast<std::size_t>(b - bindings.begin());
      if (b == bindings.end() || b->kind != r.kind || b->sampling != r.sampling || mapped[index])
        return fail(incompatible);
      mapped[index] = true;
      ++targets;
    }
    this->resources.push_back(
        {r.id, this->names.emplace_back(r.name), r.kind, r.bindings, r.sampling});
  }
  if (static_cast<std::ptrdiff_t>(targets + 1) !=
      std::ranges::count(bindings, input_group, &gpu::shader_binding::group))
    return fail(incompatible);
  if (input_alpha) {
    for (auto channel : {input_alpha->opacity, input_alpha->cutoff}) {
      id = channel;
      name = {};
      auto index = locate(input_parameters, id);
      if (index == input_parameters.size() ||
          !std::holds_alternative<caors::vec4>(input_parameters[index].initial))
        return fail(invalid_parameter);
    }
    this->alpha = input_alpha;
  }
  return {};
}
} // namespace detail

caors::result<material_layout, layout_error>
material_layout::resolve(gpu::shader_format target, const gpu::reflected_entry& entry,
                         material_layout_desc desc) {
  auto data = std::make_shared<detail::layout_data>();
  if (auto error = data->initialize(target, entry, desc, true))
    return caors::unexpected{std::move(*error)};
  return material_layout(std::move(data));
}
gpu::shader_format material_layout::target() const noexcept { return data_->target; }
std::uint32_t material_layout::group_index() const noexcept { return data_->group; }
std::uint32_t material_layout::uniform_binding() const noexcept { return data_->binding; }
std::size_t material_layout::byte_size() const noexcept { return data_->bytes; }
const gpu::shader_member* material_layout::field(parameter_id id) const noexcept {
  auto i = detail::locate(data_->parameters, id);
  return i < data_->fields.size() ? &data_->fields[i] : nullptr;
}
const resource_parameter_desc* material_layout::resource(parameter_id id) const noexcept {
  return data_->resource(id);
}
material_result<caors::vector<std::byte>>
material_layout::pack(std::span<const parameter_edit> edits) const {
  auto& d = *data_;
  if (edits.size() > d.parameters.size())
    return caors::unexpected{invalid_parameter};
  caors::vector<const parameter_value*> overrides(d.parameters.size());
  for (auto& edit : edits) {
    auto i = detail::locate(d.parameters, edit.id);
    if (i == d.parameters.size() || overrides[i])
      return caors::unexpected{invalid_parameter};
    auto& initial = d.parameters[i].initial;
    if (edit.value && (!detail::same_type(initial, *edit.value) || !detail::finite(*edit.value)))
      return caors::unexpected{invalid_parameter};
    overrides[i] = edit.value ? &*edit.value : &initial;
  }
  caors::vector<std::byte> result(d.bytes, std::byte{});
  for (std::size_t i = 0; i < d.fields.size(); ++i)
    detail::pack_field(result.data() + d.fields[i].offset, d.fields[i],
                       overrides[i] ? *overrides[i] : d.parameters[i].initial);
  return result;
}
layout_compatibility material_layout::compare(const material_layout& next) const noexcept {
  auto& a = *data_;
  auto& b = *next.data_;
  if (a.family != b.family || a.parameters.size() != b.parameters.size() ||
      a.resources.size() != b.resources.size())
    return {};
  bool bytes = a.bytes == b.bytes;
  bool bindings = bytes && a.group == b.group && a.binding == b.binding;
  for (std::size_t i = 0; i < a.parameters.size(); ++i) {
    auto& p = a.parameters[i];
    auto j = detail::locate(b.parameters, p.id);
    if (j == b.parameters.size() || !detail::same_type(p.initial, b.parameters[j].initial))
      return {};
    auto& x = a.fields[i];
    auto& y = b.fields[j];
    bytes = bytes && x.scalar != gpu::scalar_kind::unknown && x.scalar == y.scalar &&
            x.lanes == y.lanes && x.offset == y.offset && x.size == y.size &&
            x.stride == y.stride && x.count == y.count && x.matrix == y.matrix &&
            x.alignment == y.alignment;
  }
  for (auto& r : a.resources) {
    auto* other = b.resource(r.id);
    if (!other || r.kind != other->kind || r.sampling != other->sampling)
      return {};
    bindings = bindings && std::ranges::is_permutation(r.bindings, other->bindings);
  }
  return {true, bytes, bindings};
}
} // namespace granit::rendering
