// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "host.h"
#include <granit/render_graph/graph.h>

int main() {
  using namespace sample;
  namespace rg = granit::render_graph;
  return run([](host& h, gpu::device& d) {
    rg::builder graph;
    auto tmp = get(
        graph.create_buffer("tmp", 4, gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst));
    auto data = get(graph.clear_buffer("clear", tmp, {0, 4}));
    get(graph.read_buffer("download", data, {0, 4}));
    auto plan = get(std::move(graph).compile());
    rg::execution execution(std::move(plan));
    get(execution.begin(d));
    wait(h, [&] { return execution.poll(d); });
    h.submit(get(execution.submit(d)));
  });
}
