// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/deque.h>
#include <granit/rendering/material_layout.h>
namespace granit::rendering::detail {
template <class T>
constexpr bool matrix_array =
    std::is_same_v<T, caors::vector<caors::mat3>> || std::is_same_v<T, caors::vector<caors::mat4>>;

bool finite(const parameter_value&);
bool same_type(const parameter_value&, const parameter_value&);
void pack_field(std::byte*, const gpu::shader_member&, const parameter_value&);
std::size_t locate(std::span<const parameter_desc>, parameter_id);
struct layout_data {
  caors::string family;
  gpu::shader_format target{};
  std::uint32_t binding{}, group{};
  std::size_t bytes{};
  caors::deque<caors::string> names;
  caors::vector<parameter_desc> parameters;
  caors::vector<resource_parameter_desc> resources;
  const resource_parameter_desc* resource(parameter_id id) const noexcept {
    auto it = std::ranges::find(resources, id, &resource_parameter_desc::id);
    return it == resources.end() ? nullptr : &*it;
  }
  caors::vector<gpu::shader_member> fields;
  std::optional<alpha_parameters> alpha;
  std::optional<layout_error> initialize(gpu::shader_format format,
                                         const gpu::reflected_entry& entry,
                                         material_layout_desc desc, bool strict);
};
} // namespace granit::rendering::detail
