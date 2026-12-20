// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <granit/rendering/pipeline.h>

namespace graph_test {
namespace rd = granit::rendering;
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
  std::optional<rg::compiled_plan> replay;
  std::optional<gpu::readback> download;
  std::optional<gpu::submission> done;
  unsigned round{};
  static constexpr std::array<std::uint32_t, 4> values{1, 3, 5, 7};

  void buffers() {
    rg::builder graph;
    input = graph.import_buffer("src", 16, both).value();
    output = graph.import_buffer("dst", 16, both).value();
    auto scratch = graph.create_buffer("scratch", 16, both).value();
    auto unused = graph.create_buffer("unused", 16, both).value();
    auto dead = graph.add_pass("dead").value();
    GRAPH_CHECK(graph.write(dead, unused, rg::write_mode::discard, {}, rg::coverage::full).ok());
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
    GRAPH_CHECK(graph.output(final).ok());
    GRAPH_CHECK(graph.read(read, final).ok());
    GRAPH_CHECK(graph.side_effect(read).ok());
    GRAPH_CHECK(
        graph.record(read, final, [](const auto& v, rg::recorder& r) { r.read_buffer(v, {0, 16}); })
            .ok());
    auto plan = std::move(graph).finish().value().compile().value();
    GRAPH_CHECK(plan.order().size() == 3 && plan.order().front() == "stage" &&
                plan.order().back() == "download");
    auto passes = plan.pass_decisions();
    GRAPH_CHECK(passes.size() == 4 && passes[0].reason == rg::pass_reason::unused &&
                passes[1].reason == rg::pass_reason::side_effect &&
                passes[2].reason == rg::pass_reason::data_dependency &&
                passes[3].reason == rg::pass_reason::output);
    run.emplace(std::move(plan), rg::allocation_tracking::enabled);
  }

  struct clear_feature {
    rd::key<rg::version> output;
    rd::readiness prepare(const rd::feature_input&) { return rd::readiness::ready; }
    bool build(const rd::feature_input&, rd::blackboard& board, rg::builder& graph) {
      GRAPH_CHECK(!board.get(output));
      auto usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src;
      auto color = graph.create_texture("color", {8, 4, 2, 2, {}, usage}).value();
      auto clear = graph.add_pass("clear").value();
      gpu::texture_view_desc range{1, 1, 1, 1};
      auto ready =
          graph.write(clear, color, rg::write_mode::discard, range, rg::coverage::full).value();
      GRAPH_CHECK(graph
                      .record(clear, ready,
                              [](const auto& v, rg::recorder& r) { r.clear_texture(v, 1, 1); })
                      .ok());

      return board.put(output, ready);
    }
  };
  struct download_feature {
    rd::key<rg::version> input;
    rd::readiness prepare(const rd::feature_input& ctx) {
      return ctx.inputs.get(input) ? rd::readiness::ready : rd::readiness::missing_input;
    }
    bool build(const rd::feature_input& ctx, rd::blackboard&, rg::builder& graph) {
      auto ready = *ctx.inputs.get(input);
      gpu::texture_view_desc range{1, 1, 1, 1};
      auto read = graph.add_pass("download").value();
      GRAPH_CHECK(graph.read(read, ready, range).ok());
      GRAPH_CHECK(graph.side_effect(read).ok());
      GRAPH_CHECK(
          graph.record(read, ready, [](const auto& v, rg::recorder& r) { r.read_texture(v, 1, 1); })
              .ok());

      return true;
    }
  };
  void texture(gpu::device& d, gpu::device& peer) {
    rd::pipeline_definition recipe;
    rd::key<rg::version> color, other;
    recipe.add(rd::requirement::optional,
               [other](const gpu::device&) { return download_feature{other}; });
    recipe.add(rd::requirement::required,
               [color](const gpu::device&) { return clear_feature{color}; });
    recipe.add(rd::requirement::required,
               [color](const gpu::device&) { return download_feature{color}; });
    auto main = recipe.instantiate(d).value();
    recipe.add(rd::requirement::required,
               [other](const gpu::device&) { return download_feature{other}; });
    auto missing = recipe.instantiate(d).value();
    rd::frame frame{1, 1, 1, 8, 4};
    GRAPH_CHECK(main.build(peer, frame).failed());
    auto error = missing.build(d, frame).error();
    GRAPH_CHECK(error.index == 3 && error.reason == rd::readiness::missing_input);
    auto built = main.build(d, frame).value();
    GRAPH_CHECK(built.skipped.size() == 1 && built.skipped.front().index == 0);
    GRAPH_CHECK(main.build(d, frame).failed());
    ++frame.serial;
    GRAPH_CHECK(main.build(d, frame).ok());
    replay = built.plan;
    run.emplace(std::move(built.plan));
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
      auto denied = run->allocations();
      GRAPH_CHECK(
          denied.size() == 4 && denied[0].status == rg::allocation_status::imported &&
          denied[1].status == rg::allocation_status::imported && denied[2].name == "scratch" &&
          denied[2].status == rg::allocation_status::budget_exceeded && denied[2].required == 16 &&
          denied[2].available == 15 && denied[3].status == rg::allocation_status::unused);
      GRAPH_CHECK(run->begin(d, imports, 16).ok());
      GRAPH_CHECK(run->allocations()[2].status == rg::allocation_status::pending);
      GRAPH_CHECK(run->poll(peer).failed());
      GRAPH_CHECK(run->allocations()[2].status == rg::allocation_status::abandoned);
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
        GRAPH_CHECK(run->allocations()[2].status == rg::allocation_status::allocated);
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
        texture(d, peer);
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
      GRAPH_CHECK(run->allocations()[2].status == rg::allocation_status::reused &&
                  run->allocations()[2].reuse == rg::reuse_reason::previous_succeeded);
      ++round;
      return false;
    }
    GRAPH_CHECK(bytes->value().width == 4 && bytes->value().height == 2 && data.size() == 32);
    for (auto value : data)
      GRAPH_CHECK(value == std::byte{});
    download.reset();
    done.reset();
    if (round == 3) {
      // 同一计划切换诊断后重放，两次都必须读到相同尺寸及逐字节为零的像素。
      GRAPH_CHECK(run->allocations().empty());
      GRAPH_CHECK(replay->order().size() == 2 && replay->order()[0] == "clear" &&
                  replay->order()[1] == "download");
      run.emplace(*replay, rg::allocation_tracking::enabled);
      ++round;
      GRAPH_CHECK(run->begin(d, {}, 320).ok());
      return false;
    }
    GRAPH_CHECK(run->allocations().size() == 1 &&
                run->allocations()[0].status == rg::allocation_status::allocated);
    run.reset();
    replay.reset();
    std::puts("graph-decisions-ok");
    std::puts("graph-execution-ok");
    return true;
  }
};
#undef GRAPH_CHECK
} // namespace graph_test
