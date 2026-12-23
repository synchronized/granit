// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../shared/resource_shape.h"
#include "definition.h"
#include <algorithm>
#include <caors/containers/string.h>
#include <string>
#include <type_traits>
#include <vector>

namespace granit::render_graph {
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
         (!required.cube_compatible || actual.cube_compatible) &&
         actual.format == required.format && (actual.usage | required.usage) == actual.usage;
}
}
builder::builder() : data_(std::make_shared<detail::definition>()) {}
caors::result<buffer_slot, issue> builder::import_buffer(std::string_view name, std::uint64_t bytes,
                                                         gpu::buffer_usage usage) {
  if (!data_ || !available(data_->resources, name) ||
      !gpu::detail::valid_buffer_shape(bytes, usage))
    return caors::unexpected{issue::invalid_resource};
  data_->resources.push_back({caors::string(name), gpu::buffer_desc{bytes, usage}});
  return buffer_slot(version(data_, data_->resources.size() - 1));
}
caors::result<texture_slot, issue> builder::import_texture(std::string_view name,
                                                           gpu::texture_desc desc) {
  if (!data_ || !available(data_->resources, name) || !gpu::detail::valid_texture_shape(desc))
    return caors::unexpected{issue::invalid_resource};
  data_->resources.push_back({caors::string(name), desc});
  return texture_slot(version(data_, data_->resources.size() - 1));
}
caors::result<texture_slot, issue>
builder::import_texture(std::string_view name, gpu::texture_desc desc,
                        std::shared_ptr<const gpu::texture> image) {
  if (!image)
    return caors::unexpected{issue::invalid_resource};
  auto slot = import_texture(name, desc);
  if (slot.ok()) {
    data_->fixed.emplace_back(slot.value(), image->ref());
    data_->resources.back().owner = std::move(image);
  }
  return slot;
}
caors::result<void, issue> builder::observe(pass p, const pass_observer& observer) {
  if (!data_ || p.owner_.lock() != data_ || !observer.last_ || data_->passes[p.index_].observer)
    return caors::unexpected{issue::invalid_pass};
  data_->passes[p.index_].observer = observer;
  return {};
}
caors::result<pass, issue> builder::add_pass(std::string_view name) {
  if (!data_ || !available(data_->passes, name))
    return caors::unexpected{issue::invalid_pass};
  data_->passes.emplace_back(caors::string(name));
  return pass(data_, data_->passes.size() - 1);
}
caors::result<version, issue> builder::create_buffer(std::string_view name, std::uint64_t bytes,
                                                     gpu::buffer_usage usage) {
  auto s = import_buffer(name, bytes, usage);
  if (s.failed())
    return caors::unexpected{s.error()};
  data_->resources.back().transient = true;
  return s.value().initial();
}
caors::result<version, issue> builder::create_texture(std::string_view name,
                                                      gpu::texture_desc desc) {
  auto s = import_texture(name, desc);
  if (s.failed())
    return caors::unexpected{s.error()};
  data_->resources.back().transient = true;
  return s.value().initial();
}
caors::result<pass, issue> builder::transfer(std::string_view name, version& v, access_range range,
                                             bool clear) {
  if (!data_ || v.owner_.lock() != data_)
    return caors::unexpected{issue::invalid_resource};
  auto& resource = data_->resources[v.index_];
  if (auto* bytes = std::get_if<buffer_range>(&range)) {
    auto* desc = std::get_if<gpu::buffer_desc>(&resource.desc);
    auto usage = clear ? gpu::buffer_usage::copy_dst : gpu::buffer_usage::copy_src;
    if (!desc || (desc->usage | usage) != desc->usage)
      return caors::unexpected{issue::incompatible_resource};
    if ((bytes->offset | bytes->size) & 3u)
      return caors::unexpected{issue::invalid_range};
  } else {
    auto* desc = std::get_if<gpu::texture_desc>(&resource.desc);
    auto usage = clear ? gpu::texture_usage::render_attachment : gpu::texture_usage::copy_src;
    if (!desc || (desc->usage | usage) != desc->usage ||
        (clear && desc->format == gpu::texture_format::depth32_float))
      return caors::unexpected{issue::incompatible_resource};
  }
  auto p = add_pass(name);
  if (!p)
    return caors::unexpected{p.error()};
  // 复用普通声明接口，录制登记失败时一并撤销写版本与通道，名称可立即重用。
  struct rollback {
    detail::definition* graph;
    detail::resource& resource;
    std::size_t writers;
    ~rollback() {
      if (graph) {
        if (resource.writers.size() > writers)
          resource.writers.pop_back();
        graph->passes.pop_back();
      }
    }
  } guard{data_.get(), resource, resource.writers.size()};
  if (clear) {
    auto out = write(*p, v, write_mode::discard, range, coverage::full);
    if (!out)
      return caors::unexpected{out.error()};
    v = *out;
  } else {
    auto input = read(*p, v, range);
    if (!input)
      return caors::unexpected{input.error()};
    data_->passes.back().side_effect = true;
  }
  auto recorded = record(*p, v, [clear, range](version target, recorder& r) {
    if (auto* bytes = std::get_if<buffer_range>(&range)) {
      if (clear)
        r.clear_buffer(target, *bytes);
      else
        r.read_buffer(target, *bytes);
    } else {
      auto view = std::get<gpu::texture_view_desc>(range);
      if (clear)
        r.clear_texture(target, view.base_mip, view.base_layer);
      else
        r.read_texture(target, view.base_mip, view.base_layer);
    }
  });
  if (!recorded)
    return caors::unexpected{recorded.error()};
  guard.graph = nullptr;
  return p;
}

caors::result<version, issue> builder::clear_buffer(std::string_view name, version dst,
                                                    buffer_range range) {
  auto p = transfer(name, dst, range, true);
  if (!p)
    return caors::unexpected{p.error()};
  return dst;
}
caors::result<version, issue> builder::clear_texture(std::string_view name, version dst,
                                                     std::uint32_t mip, std::uint32_t layer) {
  auto p = transfer(name, dst, gpu::texture_view_desc{mip, 1, layer, 1}, true);
  if (!p)
    return caors::unexpected{p.error()};
  return dst;
}
caors::result<pass, issue> builder::read_buffer(std::string_view name, version src,
                                                buffer_range range) {
  return transfer(name, src, range, false);
}
caors::result<pass, issue> builder::read_texture(std::string_view name, version src,
                                                 std::uint32_t mip, std::uint32_t layer) {
  return transfer(name, src, gpu::texture_view_desc{mip, 1, layer, 1}, false);
}
caors::result<version, issue> builder::access(pass p, version v, std::optional<write_mode> mode,
                                              access_range range, coverage extent) {
  if (!data_ || p.owner_.lock() != data_)
    return caors::unexpected{issue::invalid_pass};
  if (v.owner_.lock() != data_)
    return caors::unexpected{issue::invalid_resource};
  auto& r = data_->resources[v.index_];
  if (mode && (r.output || v.revision_ != r.writers.size()))
    return caors::unexpected{issue::stale_version};
  auto& accesses = data_->passes[p.index_].accesses;
  if (std::ranges::any_of(accesses, [&](auto& a) { return a.resource_index == v.index_; }))
    return caors::unexpected{issue::conflicting_access};
  auto ranges = detail::normalize(r, range);
  if (ranges.empty())
    return caors::unexpected{issue::invalid_range};
  // 沿指定版本反向寻找最后一次完整覆盖。导入资源未命中的部分留给提交时检查。
  if (mode != write_mode::discard) {
    auto missing = ranges;
    for (auto i = v.revision_; i && !missing.empty(); --i) {
      auto w = r.writers[i - 1];
      auto& a = data_->passes[w.pass_index].accesses[w.access_index];
      if (a.extent == coverage::full)
        detail::subtract(missing, a.ranges);
      else if (a.mode == write_mode::discard && detail::intersects(missing, a.ranges))
        return caors::unexpected{issue::uninitialized};
    }
    if (r.transient && !missing.empty())
      return caors::unexpected{issue::uninitialized};
  }
  if (mode)
    r.writers.reserve(r.writers.size() + 1);
  accesses.push_back({v.index_, v.revision_, mode, std::move(ranges), extent});
  if (mode) {
    r.writers.push_back({p.index_, accesses.size() - 1});
    ++v.revision_;
  }
  return v;
}
caors::result<void, issue> builder::read(pass p, version v, access_range range) {
  auto result = access(p, v, std::nullopt, range, coverage::partial);
  if (result.failed())
    return caors::unexpected{result.error()};
  return {};
}
caors::result<version, issue> builder::write(pass p, version v, write_mode mode, access_range range,
                                             coverage extent) {
  if ((mode != write_mode::preserve && mode != write_mode::discard) ||
      (extent != coverage::partial && extent != coverage::full))
    return caors::unexpected{issue::conflicting_access};
  return access(p, v, mode, range, extent);
}
caors::result<void, issue> builder::attach(pass p, caors::unique_function<void(recorder&)> fn) {
  if (!data_ || p.owner_.lock() != data_ || data_->passes[p.index_].record || !fn)
    return caors::unexpected{issue::invalid_pass};
  data_->passes[p.index_].record = std::move(fn);
  return {};
}
caors::result<void, issue> builder::output(version v) {
  if (!data_ || v.owner_.lock() != data_)
    return caors::unexpected{issue::invalid_resource};
  auto& r = data_->resources[v.index_];
  if (!v.revision_ || v.revision_ != r.writers.size())
    return caors::unexpected{issue::invalid_output};
  r.output = true;
  return {};
}
caors::result<void, issue> builder::side_effect(pass p) {
  if (!data_ || p.owner_.lock() != data_)
    return caors::unexpected{issue::invalid_pass};
  data_->passes[p.index_].side_effect = true;
  return {};
}
caors::result<void, issue> builder::after(pass p, pass before) {
  if (!data_ || p.owner_.lock() != data_ || before.owner_.lock() != data_ ||
      p.index_ == before.index_)
    return caors::unexpected{issue::invalid_pass};
  data_->passes[p.index_].after.push_back(before.index_);
  return {};
}
caors::result<compiled_plan, issue> builder::compile(diagnostic* where) && {
  auto frozen = std::move(*this).finish(where);
  if (!frozen)
    return caors::unexpected{frozen.error()};
  return frozen->compile(where);
}
caors::result<graph, issue> builder::finish(diagnostic* where) && {
  if (where)
    *where = {};
  if (!data_ || data_->passes.empty())
    return caors::unexpected{issue::invalid_definition};
  for (const auto& p : data_->passes)
    if (p.accesses.empty()) {
      if (where)
        where->pass_name = p.name;
      return caors::unexpected{issue::invalid_definition};
    }
  return graph(std::move(data_));
}
caors::result<void, issue> graph::check_imports(const gpu::device& device,
                                                std::span<const binding> inputs,
                                                std::string_view* failed) const noexcept {
  if (!data_)
    return caors::unexpected{issue::invalid_definition};
  auto count = data_->fixed.size() + inputs.size();
  auto at = [&](std::size_t i) -> const binding& {
    return i < data_->fixed.size() ? data_->fixed[i] : inputs[i - data_->fixed.size()];
  };
  for (std::size_t i = 0; i < count; ++i) {
    auto& b = at(i);
    if (failed)
      *failed = {};
    if (b.input_.owner_.lock() != data_)
      return caors::unexpected{issue::invalid_resource};
    if (failed)
      *failed = data_->resources[b.input_.index_].name;
    if (data_->resources[b.input_.index_].transient)
      return caors::unexpected{issue::invalid_resource};
    for (std::size_t j = 0; j < i; ++j) {
      auto& prior = at(j);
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
  if (count != static_cast<std::size_t>(
                   std::ranges::count(data_->resources, false, &detail::resource::transient))) {
    if (failed) {
      for (std::size_t i = 0; i < data_->resources.size(); ++i) {
        if (data_->resources[i].transient)
          continue;
        std::size_t j = 0;
        while (j < count && at(j).input_.index_ != i)
          ++j;
        if (j == count) {
          *failed = data_->resources[i].name;
          break;
        }
      }
    }
    return caors::unexpected{issue::missing_binding};
  }
  return {};
}
} // namespace granit::render_graph
