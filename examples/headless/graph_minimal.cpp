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
    auto clear = get(graph.add_pass("clear"));
    auto data = get(graph.write(clear, tmp, rg::write_mode::discard, {}, rg::coverage::full));
    check(graph
              .record(clear, data,
                      [](const auto& dst, rg::recorder& r) { r.clear_buffer(dst, {0, 4}); })
              .ok());
    auto read = get(graph.add_pass("download"));
    check(graph.read(read, data).ok());
    check(graph.side_effect(read).ok());
    check(graph
              .record(read, data,
                      [](const auto& src, rg::recorder& r) { r.read_buffer(src, {0, 4}); })
              .ok());
    auto plan = get(get(std::move(graph).finish()).compile());
    rg::execution execution(std::move(plan));
    check(execution.begin(d).ok());
    h.finish([&] { return execution.poll(d); });
    h.submit(get(execution.submit(d)));
  });
}
