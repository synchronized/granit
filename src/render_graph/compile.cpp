// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "definition.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/vector.h>
#include <queue>

namespace granit::render_graph {
namespace {
struct edges {
  caors::map<std::size_t, bool> incoming;
  caors::vector<std::size_t> outgoing;
  bool live{}, output{}, feeds_data{};
};
using dag = caors::vector<edges>;

// 旧版本的读与后继写之间只有顺序约束，不能据此把无用读取拉回执行计划。
void dependencies(const detail::definition& d, dag& nodes) {
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& p = d.passes[i];
    auto& n = nodes[i];
    n.live = p.side_effect;
    for (auto previous : p.after)
      n.incoming[previous] = false;
    for (auto& a : p.accesses) {
      auto& r = d.resources[a.resource_index];
      auto needed = a.ranges;
      for (auto j = a.input; j > 0; --j) {
        auto w = r.writers[j - 1];
        auto& prior = d.passes[w.pass_index].accesses[w.access_index];
        if (!detail::intersects(a.ranges, prior.ranges))
          continue;
        if (a.mode)
          n.incoming.try_emplace(w.pass_index, false);
        if (a.mode != write_mode::discard && detail::intersects(needed, prior.ranges)) {
          n.incoming[w.pass_index] = true;
          if (prior.extent == coverage::full)
            detail::subtract(needed, prior.ranges);
        }
      }
      if (!a.mode) {
        for (auto j = a.input; j < r.writers.size(); ++j) {
          auto w = r.writers[j];
          if (detail::intersects(a.ranges, d.passes[w.pass_index].accesses[w.access_index].ranges))
            nodes[w.pass_index].incoming.try_emplace(i, false);
        }
      }
    }
  }
  // 末版可能由多次互不相交的局部写共同构成。
  for (auto& r : d.resources) {
    if (!r.output)
      continue;
    auto needed = detail::normalize(r, {});
    for (auto i = r.writers.size(); i && !needed.empty(); --i) {
      auto w = r.writers[i - 1];
      auto& a = d.passes[w.pass_index].accesses[w.access_index];
      if (!detail::intersects(needed, a.ranges))
        continue;
      nodes[w.pass_index].output = nodes[w.pass_index].live = true;
      if (a.extent == coverage::full || a.mode == write_mode::discard)
        detail::subtract(needed, a.ranges);
    }
  }
  for (std::size_t i = 0; i < nodes.size(); ++i)
    for (auto [prior, data] : nodes[i].incoming) {
      nodes[prior].outgoing.push_back(i);
      nodes[prior].feeds_data |= data;
    }
}
pass_reason explain(const edges& node, bool side_effect) noexcept {
  if (node.output)
    return side_effect ? pass_reason::output_and_side_effect : pass_reason::output;
  if (side_effect)
    return pass_reason::side_effect;
  if (node.live)
    return pass_reason::data_dependency;
  if (node.feeds_data)
    return pass_reason::consumers_culled;
  return node.outgoing.empty() ? pass_reason::unused : pass_reason::ordering_only;
}
caors::vector<std::size_t> sort_nodes(const dag& nodes, bool live_only) {
  caors::vector<std::size_t> degree(nodes.size()), order;
  std::priority_queue<std::size_t, caors::vector<std::size_t>, std::greater<>> ready;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    if (live_only && !nodes[i].live)
      continue;
    for (auto& edge : nodes[i].incoming)
      if (!live_only || nodes[edge.first].live)
        ++degree[i];
    if (!degree[i])
      ready.push(i);
  }
  while (!ready.empty()) {
    auto i = ready.top();
    ready.pop();
    order.push_back(i);
    for (auto next : nodes[i].outgoing)
      if ((!live_only || nodes[next].live) && !--degree[next])
        ready.push(next);
  }
  return order;
}
}
caors::result<compiled_plan, issue> graph::compile() const {
  if (!data_)
    return caors::unexpected{issue::invalid_definition};
  dag nodes(data_->passes.size());
  dependencies(*data_, nodes);
  auto all = sort_nodes(nodes, false);
  if (all.size() != nodes.size())
    return caors::unexpected{issue::cycle};
  for (auto it = all.rbegin(); it != all.rend(); ++it)
    if (nodes[*it].live)
      for (auto [prior, data] : nodes[*it].incoming)
        if (data)
          nodes[prior].live = true;
  auto out = std::make_shared<detail::plan>();
  out->source = data_;
  out->schedule = sort_nodes(nodes, true);
  out->decisions.reserve(nodes.size());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& pass = data_->passes[i];
    out->decisions.push_back({pass.name, explain(nodes[i], pass.side_effect)});
    if (!nodes[i].live)
      out->culled.push_back(pass.name);
  }
  caors::vector<std::optional<std::size_t>> slots(data_->resources.size());
  for (auto i : out->schedule) {
    auto& pass = data_->passes[i];
    auto pos = out->order.size();
    out->order.push_back(pass.name);
    for (auto [prior, data] : nodes[i].incoming)
      if (nodes[prior].live)
        out->edges.push_back({data_->passes[prior].name, pass.name, data});
    for (auto& a : pass.accesses) {
      auto& index = slots[a.resource_index];
      if (!index) {
        index = out->lifetimes.size();
        out->lifetimes.push_back({data_->resources[a.resource_index].name, pos, pos});
      } else
        out->lifetimes[*index].last = pos;
    }
  }
  return compiled_plan(std::move(out));
}
std::span<const std::string_view> compiled_plan::order() const noexcept { return data_->order; }
std::span<const std::string_view> compiled_plan::culled() const noexcept { return data_->culled; }
std::span<const pass_decision> compiled_plan::pass_decisions() const noexcept {
  return data_->decisions;
}
std::span<const lifetime> compiled_plan::lifetimes() const noexcept { return data_->lifetimes; }
std::span<const dependency> compiled_plan::dependencies() const noexcept { return data_->edges; }
} // namespace granit::render_graph
