// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../resource_shape.h"
#include <algorithm>
#include <granit/render_graph/graph.h>
#include <string>
#include <type_traits>
#include <vector>

namespace granit::render_graph {
namespace detail {
struct resource {
  std::string name;
  std::variant<gpu::buffer_desc, gpu::texture_desc> desc;
  std::size_t latest{};
};
struct access {
  std::size_t resource_index, input;
  std::optional<write_mode> mode;
};
struct node {
  std::string name;
  std::vector<access> accesses;
};
struct definition {
  std::vector<resource> resources;
  std::vector<node> passes;
};
}
namespace {
bool available(const auto& items, std::string_view name) {
  return !name.empty() && name.find(char{}) == name.npos &&
         std::ranges::none_of(items, [&](auto& item) { return item.name == name; });
}
bool compatible(gpu::buffer_desc required, gpu::buffer_desc actual) {
  return actual.size >= required.size && (actual.usage | required.usage) == actual.usage;
}
bool compatible(gpu::texture_desc required, gpu::texture_desc actual) {
  return actual.width == required.width && actual.height == required.height &&
         actual.layers == required.layers && actual.mip_levels == required.mip_levels &&
         actual.format == required.format && (actual.usage | required.usage) == actual.usage;
}
}
builder::builder() : data_(std::make_shared<detail::definition>()) {}
caors::result<buffer_slot, issue> builder::import_buffer(std::string_view name, std::uint64_t bytes,
                                                         gpu::buffer_usage usage) {
  if (!data_ || !available(data_->resources, name) ||
      !gpu::detail::valid_buffer_shape(bytes, usage))
    return caors::unexpected{issue::invalid_resource};
  data_->resources.push_back({std::string(name), gpu::buffer_desc{bytes, usage}});
  return buffer_slot(version(data_, data_->resources.size() - 1));
}
caors::result<texture_slot, issue> builder::import_texture(std::string_view name,
                                                           gpu::texture_desc desc) {
  if (!data_ || !available(data_->resources, name) || !gpu::detail::valid_texture_shape(desc))
    return caors::unexpected{issue::invalid_resource};
  data_->resources.push_back({std::string(name), desc});
  return texture_slot(version(data_, data_->resources.size() - 1));
}
caors::result<pass, issue> builder::add_pass(std::string_view name) {
  if (!data_ || !available(data_->passes, name))
    return caors::unexpected{issue::invalid_pass};
  data_->passes.push_back({std::string(name), {}});
  return pass(data_, data_->passes.size() - 1);
}
caors::result<version, issue> builder::access(pass p, version v, std::optional<write_mode> mode) {
  if (!data_ || p.owner_.lock() != data_)
    return caors::unexpected{issue::invalid_pass};
  if (v.owner_.lock() != data_)
    return caors::unexpected{issue::invalid_resource};
  auto& latest = data_->resources[v.index_].latest;
  if (mode && v.revision_ != latest)
    return caors::unexpected{issue::stale_version};
  auto& accesses = data_->passes[p.index_].accesses;
  if (std::ranges::any_of(accesses, [&](auto& a) { return a.resource_index == v.index_; }))
    return caors::unexpected{issue::conflicting_access};
  // 声明成功后才递增。写的输出为输入版本加一，旧读仍指向原来的生产者。
  accesses.push_back({v.index_, v.revision_, mode});
  if (mode)
    v.revision_ = ++latest;
  return v;
}
caors::result<void, issue> builder::read(pass p, version v) {
  auto result = access(p, v, std::nullopt);
  if (result.failed())
    return caors::unexpected{result.error()};
  return {};
}
caors::result<version, issue> builder::write(pass p, version v, write_mode mode) {
  if (mode > write_mode::discard || mode < write_mode::preserve)
    return caors::unexpected{issue::conflicting_access};
  return access(p, v, mode);
}
caors::result<graph, issue> builder::finish() && {
  if (!data_ || data_->passes.empty() ||
      std::ranges::any_of(data_->passes, [](auto& p) { return p.accesses.empty(); }))
    return caors::unexpected{issue::invalid_definition};
  return graph(std::move(data_));
}
caors::result<void, issue> graph::validate_imports(const gpu::device& device,
                                                   std::span<const binding> inputs) const noexcept {
  if (!data_)
    return caors::unexpected{issue::invalid_definition};
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    auto& b = inputs[i];
    if (b.input_.owner_.lock() != data_)
      return caors::unexpected{issue::invalid_resource};
    for (auto& prior : inputs.first(i)) {
      if (prior.input_.index_ == b.input_.index_)
        return caors::unexpected{issue::duplicate_binding};
      // 首版按整资源建立独立槽，禁止重绑引入编译时不可见的物理依赖。
      if (prior.ref_ == b.ref_)
        return caors::unexpected{issue::alias};
    }
    auto& required = data_->resources[b.input_.index_].desc;
    auto checked = std::visit(
        [&](auto ref) -> caors::result<void, issue> {
          auto actual = device.describe(ref);
          if (actual.failed())
            return caors::unexpected{issue::expired_resource};
          auto* desc = std::get_if<std::remove_cvref_t<decltype(actual.value())>>(&required);
          if (!desc || !compatible(*desc, actual.value()))
            return caors::unexpected{issue::incompatible_resource};
          return {};
        },
        b.ref_);
    if (checked.failed())
      return checked;
  }
  if (inputs.size() != data_->resources.size())
    return caors::unexpected{issue::missing_binding};
  return {};
}
} // namespace granit::render_graph
