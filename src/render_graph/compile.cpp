// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "definition.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/vector.h>
#include <caors/memory/arena_resource.h>
#include <queue>

namespace granit::render_graph {
namespace {
struct edges {
  explicit edges(caors::memory_resource& mem) : incoming(mem), outgoing(mem) {}
  caors::map<std::size_t, bool> incoming;
  caors::vector<std::size_t> outgoing;
  bool live{}, output{}, feeds_data{};
};
using dag = caors::vector<edges>;

// 旧版本的读与后继写之间只有顺序约束，不能据此把无用读取拉回执行计划。
void dependencies(const detail::definition& d, dag& nodes) {
  // 两个区间数组交替使用，避免单调资源保留每次区间切分的中间副本。
  detail::region needed(nodes.get_allocator()), workspace(nodes.get_allocator());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& p = d.passes[i];
    auto& n = nodes[i];
    n.live = p.side_effect;
    for (auto previous : p.after)
      n.incoming[previous] = false;
    for (auto& a : p.accesses) {
      auto& r = d.resources[a.resource_index];
      needed = a.ranges;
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
            detail::subtract(needed, prior.ranges, workspace);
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
    needed = detail::normalize(r, {});
    for (auto i = r.writers.size(); i && !needed.empty(); --i) {
      auto w = r.writers[i - 1];
      auto& a = d.passes[w.pass_index].accesses[w.access_index];
      if (!detail::intersects(needed, a.ranges))
        continue;
      nodes[w.pass_index].output = nodes[w.pass_index].live = true;
      if (a.extent == coverage::full || a.mode == write_mode::discard)
        detail::subtract(needed, a.ranges, workspace);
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
void sort_nodes(const dag& nodes, bool live_only, caors::vector<std::size_t>& order,
                const detail::definition& graph, diagnostic* where) {
  caors::vector<std::size_t> degree(nodes.size(), nodes.get_allocator());
  order.reserve(nodes.size());
  std::priority_queue<std::size_t, caors::vector<std::size_t>, std::greater<>> ready(
      std::greater<>{}, caors::vector<std::size_t>(nodes.get_allocator()));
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
  if (!where || order.size() == nodes.size())
    return;

  // 残图也含环下游的节点。逆向沿未消除的前驱走到首次重复，再按依赖方向输出闭环。
  auto current = std::size_t{0};
  while (!degree[current])
    ++current;
  caors::vector<std::size_t> path(nodes.get_allocator());
  caors::vector<std::size_t> position(nodes.size(), nodes.size(), nodes.get_allocator());
  while (position[current] == nodes.size()) {
    position[current] = path.size();
    path.push_back(current);
    for (const auto& edge : nodes[current].incoming)
      if (degree[edge.first]) {
        current = edge.first;
        break;
      }
  }
  where->pass_name = graph.passes[current].name;
  where->cycle.push_back(where->pass_name);
  for (auto i = path.size(); i > position[current]; --i)
    where->cycle.push_back(graph.passes[path[i - 1]].name);
}
}
caors::result<compiled_plan, issue> graph::compile(diagnostic* where) const {
  if (where)
    *where = {};
  if (!data_)
    return caors::unexpected{issue::invalid_definition};
  // 仅同步编译的工作集借用当前线程。计划和最终调度表保留自己的分配器。
  auto& scratch = caors::thread_scratch();
  caors::arena_scope scope(scratch);
  dag nodes(scratch);
  nodes.reserve(data_->passes.size());
  for (std::size_t i = 0; i < data_->passes.size(); ++i)
    nodes.emplace_back(scratch);
  dependencies(*data_, nodes);
  caors::vector<std::size_t> all(scratch);
  sort_nodes(nodes, false, all, *data_, where);
  if (all.size() != nodes.size())
    return caors::unexpected{issue::cycle};
  for (auto it = all.rbegin(); it != all.rend(); ++it)
    if (nodes[*it].live)
      for (auto [prior, data] : nodes[*it].incoming)
        if (data)
          nodes[prior].live = true;
  auto out = std::make_shared<detail::plan>();
  out->source = data_;
  sort_nodes(nodes, true, out->schedule, *data_, nullptr);
  out->decisions.reserve(nodes.size());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    auto& pass = data_->passes[i];
    out->decisions.push_back({pass.name, explain(nodes[i], pass.side_effect)});
    if (!nodes[i].live)
      out->culled.push_back(pass.name);
  }
  caors::vector<std::optional<std::size_t>> slots(data_->resources.size(), scratch);
  out->order.reserve(out->schedule.size());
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
