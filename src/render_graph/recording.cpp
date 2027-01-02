// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "definition.h"
#include <algorithm>
#include <caors/containers/vector.h>

namespace granit::render_graph {
namespace detail {
struct recording {
  const definition& graph;
  const node& pass;
  caors::vector<command>& commands;
  caors::vector<region> missing;
  std::optional<issue> error;
  bool& download;
  bool& surface;
  std::string_view resource{};
};
}
void recorder::fail() noexcept {
  if (!state_.error)
    state_.error = issue::recording_failed;
}
bool recorder::check(const version& v, access_range range, bool write, bool sample) {
  if (state_.error)
    return false;
  auto& s = state_;
  s.error = issue::undeclared_access;
  if (v.owner_.lock().get() != &s.graph)
    return false;
  auto& r = s.graph.resources[v.index_];
  s.resource = r.name;
  auto actual = detail::normalize(r, range);
  if (actual.empty())
    return false;
  if (auto* bytes = std::get_if<buffer_range>(&range)) {
    if ((bytes->offset | bytes->size) & 3u)
      return false;
    auto usage = std::get<gpu::buffer_desc>(r.desc).usage;
    auto need = write ? gpu::buffer_usage::copy_dst : gpu::buffer_usage::copy_src;
    if ((usage | need) != usage)
      return false;
  } else {
    auto usage = std::get<gpu::texture_desc>(r.desc).usage;
    auto need = sample  ? gpu::texture_usage::sampled
                : write ? gpu::texture_usage::render_attachment
                        : gpu::texture_usage::copy_src;
    if ((usage | need) != usage)
      return false;
  }
  for (std::size_t i = 0; i < s.pass.accesses.size(); ++i) {
    auto& a = s.pass.accesses[i];
    if (a.resource_index != v.index_)
      continue;
    if (write ? (!a.mode || v.revision_ != a.input + 1)
              : (a.mode == write_mode::discard || v.revision_ != a.input))
      return false;
    auto outside = actual;
    detail::subtract(outside, a.ranges);
    if (!outside.empty())
      return false;
    if (write)
      detail::subtract(s.missing[i], actual);
    s.error.reset();
    s.resource = {};
    return true;
  }
  return false;
}
void recorder::clear_buffer(version dst, buffer_range range) {
  if (check(dst, range, true))
    state_.commands.push_back({detail::action::clear, dst.index_, range});
}
void recorder::copy_buffer(version src, buffer_range range, version dst, std::uint64_t offset) {
  if (src.index_ == dst.index_) {
    fail();
    return;
  }
  if (check(src, range, false) && check(dst, buffer_range{offset, range.size}, true))
    state_.commands.push_back({detail::action::copy, src.index_, range, dst.index_, offset});
}
void recorder::read_buffer(version src, buffer_range range) {
  if (state_.download) {
    fail();
    return;
  }
  if (check(src, range, false)) {
    state_.download = true;
    state_.commands.push_back({detail::action::read, src.index_, range});
  }
}
void recorder::clear_texture(version dst, std::uint32_t mip, std::uint32_t layer) {
  gpu::texture_view_desc view{mip, 1, layer, 1};
  if (!check(dst, view, true))
    return;
  if (std::get<gpu::texture_desc>(state_.graph.resources[dst.index_].desc).format ==
      gpu::texture_format::depth32_float) {
    fail();
    return;
  }
  state_.commands.push_back({detail::action::clear_texture, dst.index_, {}, 0, 0, view});
}
void recorder::draw_color(version dst, gpu::graphics_pipeline_ref pipeline,
                          gpu::render_bindings inputs, std::uint32_t vertices, std::uint32_t mip,
                          std::uint32_t layer) {
  if (!vertices || vertices % 3 || pipeline == gpu::graphics_pipeline_ref{}) {
    fail();
    return;
  }
  gpu::texture_view_desc view{mip, 1, layer, 1};
  if (!check(dst, view, true))
    return;
  if (std::get<gpu::texture_desc>(state_.graph.resources[dst.index_].desc).format ==
      gpu::texture_format::depth32_float) {
    fail();
    return;
  }
  state_.commands.push_back({detail::action::draw_color,
                             dst.index_,
                             {},
                             0,
                             0,
                             view,
                             pipeline,
                             draw_bindings(inputs.groups()),
                             vertices});
}
void recorder::draw_fullscreen(version src, version dst, gpu::graphics_pipeline_ref pipeline,
                               gpu::bind_group_layout_ref layout, std::array<float, 4> constants) {
  gpu::texture_view_desc view{0, 1, 0, 1};
  if (!check(src, view, false, true) || !check(dst, view, true))
    return;
  auto& a = std::get<gpu::texture_desc>(state_.graph.resources[src.index_].desc);
  auto& b = std::get<gpu::texture_desc>(state_.graph.resources[dst.index_].desc);
  if (src.index_ == dst.index_ || !gpu::is_color_format(a.format) ||
      !gpu::is_color_format(b.format) || a.width != b.width || a.height != b.height ||
      a.layers != 1 || b.layers != 1 || a.mip_levels != 1 || b.mip_levels != 1 ||
      pipeline == gpu::graphics_pipeline_ref{} || layout == gpu::bind_group_layout_ref{}) {
    fail();
    return;
  }
  detail::command cmd{detail::action::fullscreen, dst.index_, {}, src.index_, 0, view, pipeline};
  cmd.layout = layout;
  cmd.constants = constants;
  state_.commands.push_back(std::move(cmd));
}
void recorder::draw_to_surface(version src, gpu::graphics_pipeline_ref pipeline,
                               gpu::bind_group_layout_ref layout, std::array<float, 4> constants,
                               std::optional<gpu::pixel_extent> output) {
  gpu::texture_view_desc view{0, 1, 0, 1};
  if (!check(src, view, false, true))
    return;
  auto& desc = std::get<gpu::texture_desc>(state_.graph.resources[src.index_].desc);
  if (!state_.pass.side_effect || state_.surface || !gpu::is_color_format(desc.format) ||
      desc.layers != 1 || desc.mip_levels != 1 || pipeline == gpu::graphics_pipeline_ref{} ||
      layout == gpu::bind_group_layout_ref{}) {
    fail();
    return;
  }
  state_.surface = true;
  detail::command cmd{detail::action::fullscreen, src.index_, {}, src.index_, 0, view, pipeline};
  cmd.layout = layout;
  cmd.constants = constants;
  cmd.surface = true;
  cmd.surface_size = output;
  state_.commands.push_back(std::move(cmd));
}
void recorder::draw_surface(version depth, std::span<const opaque_draw> draws,
                            std::span<const opaque_draw> early) {
  if (!state_.pass.side_effect || state_.surface || draws.empty()) {
    fail();
    return;
  }
  if (!early.empty())
    record_opaque({}, depth, early);
  if (state_.error)
    return;
  record_opaque({}, depth, draws);
  if (state_.error)
    return;
  auto& cmd = state_.commands.back();
  cmd.target = depth.index_;
  cmd.op = detail::action::draw_opaque;
  cmd.preserve_depth = !early.empty();
  cmd.surface = true;
  state_.surface = true;
}
void recorder::draw_opaque(version color, version depth, std::span<const opaque_draw> draws) {
  record_opaque(color, depth, draws);
}
void recorder::draw_prepassed(version color, version depth, std::span<const opaque_draw> early,
                              std::span<const opaque_draw> draws) {
  record_opaque({}, depth, early);
  if (state_.error)
    return;
  record_opaque(color, depth, draws);
  if (!state_.error)
    state_.commands.back().preserve_depth = true;
}
void recorder::draw_depth(version depth, std::span<const opaque_draw> draws) {
  record_opaque({}, depth, draws);
}
void recorder::record_opaque(std::optional<version> color, version depth,
                             std::span<const opaque_draw> draws) {
  gpu::texture_view_desc view{0, 1, 0, 1};
  if (!check(depth, view, true))
    return;
  auto& b = std::get<gpu::texture_desc>(state_.graph.resources[depth.index_].desc);
  if (b.format != gpu::texture_format::depth32_float || b.layers != 1 || b.mip_levels != 1) {
    fail();
    return;
  }
  detail::command op{detail::action::draw_depth, depth.index_, {}, 0, 0, view};
  if (color) {
    if (!check(*color, view, true))
      return;
    auto& a = std::get<gpu::texture_desc>(state_.graph.resources[color->index_].desc);
    if (!gpu::is_color_format(a.format) || a.width != b.width || a.height != b.height ||
        a.layers != 1 || a.mip_levels != 1) {
      fail();
      return;
    }
    op.op = detail::action::draw_opaque;
    op.resource = color->index_;
    op.target = depth.index_;
  }
  for (auto& draw : draws)
    if (!draw.vertices || !draw.instances ||
        (draw.streams.empty() ? (draw.vertices % 3 || draw.indices || draw.first || draw.count ||
                                 draw.instances != 1)
                              : (!draw.count || draw.count % 3)) ||
        draw.pipeline == gpu::graphics_pipeline_ref{}) {
      fail();
      return;
    }
  op.draws.assign(draws.begin(), draws.end());
  state_.commands.push_back(std::move(op));
}
void recorder::draw_layer(version color, gpu::texture_format format, std::uint32_t width,
                          std::uint32_t height, std::span<const opaque_draw> draws,
                          std::optional<version> depth) {
  gpu::texture_view_desc view{0, 1, 0, 1};
  if (!check(color, view, true))
    return;
  const auto& a = std::get<gpu::texture_desc>(state_.graph.resources[color.index_].desc);
  if (!gpu::is_color_format(format) || a.format != format || a.width != width ||
      a.height != height || a.layers != 1 || a.mip_levels != 1) {
    fail();
    return;
  }
  detail::command op{detail::action::layer, color.index_, {}, 0, 0, view};
  for (auto& access : state_.pass.accesses)
    if (access.resource_index == color.index_ && access.mode == write_mode::preserve)
      op.load = gpu::attachment_load::load;
  if (depth) {
    if (!check(*depth, view, true))
      return;
    auto& z = std::get<gpu::texture_desc>(state_.graph.resources[depth->index_].desc);
    bool preserve = false;
    for (auto& access : state_.pass.accesses)
      if (access.resource_index == depth->index_ && access.mode == write_mode::preserve)
        preserve = true;
    if (!preserve || op.load != gpu::attachment_load::load ||
        z.format != gpu::texture_format::depth32_float || z.width != width || z.height != height ||
        z.layers != 1 || z.mip_levels != 1) {
      fail();
      return;
    }
    op.op = detail::action::draw_opaque;
    op.target = depth->index_;
  }
  for (auto& draw : draws)
    if (!draw.vertices || draw.streams.empty() || !draw.count || draw.count % 3 ||
        !draw.instances || draw.pipeline == gpu::graphics_pipeline_ref{}) {
      fail();
      return;
    }
  op.draws.assign(draws.begin(), draws.end());
  state_.commands.push_back(std::move(op));
}
void recorder::read_texture(version src, std::uint32_t mip, std::uint32_t layer) {
  if (state_.download) {
    fail();
    return;
  }
  gpu::texture_view_desc view{mip, 1, layer, 1};
  if (check(src, view, false)) {
    state_.download = true;
    state_.commands.push_back({detail::action::read_texture, src.index_, {}, 0, 0, view});
  }
}
caors::result<void, issue> compiled_plan::record(caors::vector<detail::command>& commands,
                                                 diagnostic* where) const {
  if (!data_)
    return caors::unexpected{issue::invalid_definition};
  // 同一定义编译出的多份计划共享回调，连同递归调用一起拒绝。
  auto& busy = data_->source->recording;
  if (busy.test_and_set())
    return caors::unexpected{issue::recording_failed};
  struct guard {
    std::atomic_flag& flag;
    ~guard() { flag.clear(); }
  } reset{busy};
  bool download = false, surface = false;
  for (auto i : data_->schedule) {
    auto& p = data_->source->passes[i];
    auto failure = [&](issue why, std::string_view resource = {}) {
      if (where) {
        where->pass_name = p.name;
        where->resource_name = resource;
      }
      return caors::unexpected{why};
    };
    if (!p.record)
      return failure(issue::invalid_pass);
    auto first = commands.size();
    detail::recording state{*data_->source, p, commands, {}, {}, download, surface};
    for (auto& a : p.accesses)
      state.missing.push_back(a.mode && a.extent == coverage::full ? a.ranges : detail::region{});
    recorder r(state);
#if defined(__cpp_exceptions)
    try {
#endif
      p.record(r);
#if defined(__cpp_exceptions)
    } catch (...) {
      return failure(issue::recording_failed);
    }
#endif
    for (auto j = first; j < commands.size(); ++j)
      commands[j].label = p.name;
    if (state.error)
      return failure(*state.error, state.resource);
    for (std::size_t j = 0; j < state.missing.size(); ++j)
      if (!state.missing[j].empty())
        return failure(issue::uninitialized,
                       state.graph.resources[p.accesses[j].resource_index].name);
  }
  return {};
}
caors::result<void, issue> compiled_plan::validate_recording(diagnostic* where) const {
  if (where)
    *where = {};
  caors::vector<detail::command> commands;
  return record(commands, where);
}
} // namespace granit::render_graph
