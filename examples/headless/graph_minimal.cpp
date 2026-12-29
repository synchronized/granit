// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "host.h"
#include <granit/render_graph/graph.h>

int main() {
  using namespace sample;
  namespace rg = granit::render_graph;
  return run([](gpu::device& d) -> caors::task<void> {
    rg::builder graph;
    auto tmp = get(
        graph.create_buffer("tmp", 4, gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst));
    auto data = get(graph.clear_buffer("clear", tmp, {0, 4}));
    get(graph.read_buffer("download", data, {0, 4}));
    auto plan = get(std::move(graph).compile());
    rg::execution execution(std::move(plan));
    get(execution.begin(d));
    while (!get(execution.poll(d)))
      co_await next_tick();
    co_await print_readback(get(execution.submit(d)));
  });
}
