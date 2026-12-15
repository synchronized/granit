// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <granit/render_graph/graph.h>

namespace graph_test {
namespace rg = granit::render_graph;
namespace gpu = granit::gpu;

#define GRAPH_CHECK(expr)                                                                          \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "graph failed at %d: %s\n", __LINE__, #expr);                           \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

class scenario {
  static constexpr auto both = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst;
  struct transfer {
    rg::version src, dst;
  };
  rg::buffer_slot input, output;
  gpu::buffer src, dst;
  gpu::buffer_request a, b;
  std::optional<rg::execution> run;
  std::optional<gpu::readback> download;
  std::optional<gpu::submission> done;
  unsigned round{};
  static constexpr std::array<std::uint32_t, 4> values{1, 3, 5, 7};

  void buffers() {
    rg::builder graph;
    input = graph.import_buffer("src", 16, both).value();
    output = graph.import_buffer("dst", 16, both).value();
    auto scratch = graph.create_buffer("scratch", 16, both).value();
    auto read = graph.add_pass("download").value();
    auto copy = [&](const char* name, rg::version from, rg::version to) {
      auto p = graph.add_pass(name).value();
      GRAPH_CHECK(graph.read(p, from).ok());
      auto next = graph.write(p, to, rg::write_mode::discard, {}, rg::coverage::full).value();
      GRAPH_CHECK(graph
                      .record(p, transfer{from, next},
                              [](const transfer& data, rg::recorder& r) {
                                r.copy_buffer(data.src, {0, 16}, data.dst, 0);
                              })
                      .ok());
      return next;
    };
    auto middle = copy("stage", input.initial(), scratch);
    auto final = copy("publish", middle, output.initial());
    GRAPH_CHECK(graph.read(read, final).ok());
    GRAPH_CHECK(graph.side_effect(read).ok());
    GRAPH_CHECK(
        graph.record(read, final, [](const auto& v, rg::recorder& r) { r.read_buffer(v, {0, 16}); })
            .ok());
    auto plan = std::move(graph).finish().value().compile().value();
    GRAPH_CHECK(plan.order().size() == 3 && plan.order().front() == "stage" &&
                plan.order().back() == "download");
    run.emplace(std::move(plan));
  }
  void texture() {
    rg::builder graph;
    auto usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src;
    auto color = graph.create_texture("color", {8, 4, 2, 2, {}, usage}).value();
    auto clear = graph.add_pass("clear").value();
    gpu::texture_view_desc range{1, 1, 1, 1};
    auto ready =
        graph.write(clear, color, rg::write_mode::discard, range, rg::coverage::full).value();
    GRAPH_CHECK(
        graph.record(clear, ready, [](const auto& v, rg::recorder& r) { r.clear_texture(v, 1, 1); })
            .ok());
    auto read = graph.add_pass("download").value();
    GRAPH_CHECK(graph.read(read, ready, range).ok());
    GRAPH_CHECK(graph.side_effect(read).ok());
    GRAPH_CHECK(
        graph.record(read, ready, [](const auto& v, rg::recorder& r) { r.read_texture(v, 1, 1); })
            .ok());
    run.emplace(std::move(graph).finish().value().compile().value());
  }
  static bool take(gpu::buffer_request& pending, gpu::buffer& owner) {
    if (!owner.empty())
      return true;
    auto result = pending.try_take();
    if (!result)
      return false;
    GRAPH_CHECK(result->ok());
    owner = std::move(*result).value();
    return true;
  }

public:
  void start(gpu::device& d) {
    a = d.request_buffer({16, both});
    b = d.request_buffer({16, both});
  }
  bool step(gpu::device& d, gpu::device& peer) {
    if (!run) {
      if (!take(a, src) || !take(b, dst))
        return false;
      buffers();
      rg::binding imports[] = {{input, src.ref()}, {output, dst.ref()}};
      GRAPH_CHECK(run->begin(d, imports, 15).error() == rg::issue::budget_exceeded);
      GRAPH_CHECK(run->begin(d, imports, 16).ok());
      GRAPH_CHECK(run->poll(peer).failed());
      GRAPH_CHECK(run->begin(d, imports, 16).ok());
      GRAPH_CHECK(run->begin(d, imports).failed());
      GRAPH_CHECK(run->submit(d).failed());
    }
    if (!download) {
      auto ready = run->poll(d);
      GRAPH_CHECK(ready.ok());
      if (!ready.value())
        return false;
      if (round == 0) {
        auto rejected = run->submit(d).value();
        GRAPH_CHECK(rejected.status == gpu::submit_status::rejected_reusable &&
                    rejected.issue == gpu::submit_issue::uninitialized_read);
        auto encoder = d.create_command_encoder().value();
        GRAPH_CHECK(encoder.upload_buffer(src.ref(), 0, std::as_bytes(std::span(values))).ok());
        auto upload = std::move(encoder).finish().value();
        GRAPH_CHECK(d.default_queue().submit(upload).status == gpu::submit_status::accepted);
      }
      if (round == 2) {
        src.reset();
        GRAPH_CHECK(run->submit(d).error() == rg::issue::expired_resource);
        dst.reset();
        texture();
        ++round;
        GRAPH_CHECK(run->begin(d, {}, 319).error() == rg::issue::budget_exceeded);
        GRAPH_CHECK(run->begin(d, {}, 320).ok());
        return false;
      }
      auto receipt = run->submit(d).value();
      GRAPH_CHECK(receipt.status == gpu::submit_status::accepted && receipt.download &&
                  receipt.observer);
      GRAPH_CHECK(run->submit(d).failed());
      done = receipt.observer;
      download = receipt.download;
    }
    auto bytes = download->status();
    if (!bytes || !done->status())
      return false;
    GRAPH_CHECK(done->status()->ok() && bytes->ok());
    auto data = bytes->value().bytes.view();
    if (round < 2) {
      auto expected = std::as_bytes(std::span(values));
      GRAPH_CHECK(std::ranges::equal(data, expected));
      download.reset();
      done.reset();
      rg::binding swapped[] = {{output, src.ref()}, {input, dst.ref()}};
      GRAPH_CHECK(run->begin(d, swapped, 16).ok());
      GRAPH_CHECK(run->reused() == 1);
      ++round;
      return false;
    }
    GRAPH_CHECK(bytes->value().width == 4 && bytes->value().height == 2 && data.size() == 32);
    for (auto value : data)
      GRAPH_CHECK(value == std::byte{});
    download.reset();
    done.reset();
    run.reset();
    std::puts("graph-execution-ok");
    return true;
  }
};
#undef GRAPH_CHECK
} // namespace graph_test
