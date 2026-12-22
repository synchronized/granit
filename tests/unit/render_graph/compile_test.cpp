// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/memory/arena_resource.h>
#include <catch2/catch_test_macros.hpp>
#include <granit/render_graph/graph.h>

namespace granit::render_graph {
namespace {
constexpr auto both = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst;
constexpr auto full = coverage::full;
constexpr auto discard = write_mode::discard;
}
TEST_CASE("临时内容按版本和字节区间检查，丢弃写不承诺全覆盖", "[graph]") {
  builder b;
  auto v = b.create_buffer("x", 16, both).value();
  auto reader = b.add_pass("read").value();
  auto first = b.add_pass("first").value();
  CHECK(b.read(reader, v).error() == issue::uninitialized);
  CHECK(b.write(first, v, write_mode::preserve).error() == issue::uninitialized);
  CHECK(b.read(reader, v, buffer_range{8, UINT64_MAX}).error() == issue::invalid_range);
  CHECK(b.read(reader, v, gpu::texture_view_desc{}).error() == issue::invalid_range);
  auto lo = b.write(first, v, discard, buffer_range{0, 8}, full).value();
  CHECK(b.read(reader, lo).error() == issue::uninitialized);
  auto hi = b.write(b.add_pass("second").value(), lo, discard, buffer_range{8, 8}, full).value();
  CHECK(b.read(reader, hi).ok());
  auto invalid = b.write(b.add_pass("invalidate").value(), hi, discard, buffer_range{4, 4}).value();
  auto late = b.add_pass("late").value();
  CHECK(b.read(late, invalid).error() == issue::uninitialized);
  CHECK(b.read(late, invalid, buffer_range{8, 8}).ok());
  CHECK(b.output(hi).failed());
  CHECK(b.side_effect(reader).ok());
  auto plan = std::move(b).finish().value().compile().value();
  REQUIRE(plan.order().size() == 3);
  CHECK(plan.order()[0] == "first");
  CHECK(plan.order()[1] == "second");
  CHECK(plan.order()[2] == "read");
  CHECK(plan.dependencies().size() == 2);
  REQUIRE(plan.lifetimes().size() == 1);
  CHECK(plan.lifetimes()[0].first == 0);
  CHECK(plan.lifetimes()[0].last == 2);
}
TEST_CASE("裁剪解释区分孤立节点与只供被裁剪节点读取的生产者", "[graph]") {
  builder b;
  auto make = b.add_pass("make").value();
  auto dead = b.add_pass("dead").value();
  auto keep = b.add_pass("keep").value();
  auto x = b.create_buffer("x", 16, both).value();
  auto y = b.create_buffer("y", 16, both).value();
  auto unused = b.write(make, x, discard, {}, full).value();
  REQUIRE(b.read(dead, unused).ok());
  REQUIRE(b.output(b.write(keep, y, discard, {}, full).value()).ok());
  REQUIRE(b.side_effect(keep).ok());
  auto plan = std::move(b).finish().value().compile().value();
  auto decisions = plan.pass_decisions();
  REQUIRE(decisions.size() == 3);
  CHECK(decisions[0].reason == pass_reason::consumers_culled);
  CHECK(decisions[1].reason == pass_reason::unused);
  CHECK(decisions[2].reason == pass_reason::output_and_side_effect);
  CHECK(plan.culled().size() == 2);
  CHECK(plan.order().size() == 1);
  CHECK(plan.lifetimes().size() == 1);
  CHECK(execution(plan).allocations().empty());
}

TEST_CASE("纹理按层和级别保持独立有效性", "[graph]") {
  builder b;
  auto image =
      b.create_texture("image", {4, 4, 2, 3, {}, gpu::texture_usage::render_attachment}).value();
  auto clear = b.add_pass("clear").value();
  auto v = b.write(clear, image, discard, gpu::texture_view_desc{0, 1, 1, 1}, full).value();
  auto read = b.add_pass("read").value();
  CHECK(b.read(read, v, gpu::texture_view_desc{1, 1, 1, 1}).error() == issue::uninitialized);
  CHECK(b.read(read, v, gpu::texture_view_desc{0, 1, 0, 1}).error() == issue::uninitialized);
  CHECK(b.read(read, v, gpu::texture_view_desc{0, 4, 1, 1}).error() == issue::invalid_range);
  CHECK(b.read(read, v, gpu::texture_view_desc{0, 1, 1, 1}).ok());
  CHECK(b.record(clear, v, [](const auto& output, recorder& r) {
           r.clear_texture(output, 0, 1);
         }).ok());
  CHECK(b.output(v).ok());
  auto plan = std::move(b).finish().value().compile().value();
  CHECK(plan.validate_recording().ok());
}
TEST_CASE("旧版本先读后写，顺序边不保留无副作用节点，循环被拒绝", "[graph]") {
  for (bool cycle : {false, true}) {
    builder b;
    auto v = b.import_buffer("x", 16, both).value().initial();
    auto write = b.add_pass("write").value();
    auto old = b.add_pass("old").value();
    auto dead = b.add_pass("dead").value();
    auto output = b.write(write, v, discard, {}, full).value();
    CHECK(b.read(old, v).ok());
    CHECK(b.read(dead, v).ok());
    CHECK(b.after(old, dead).ok());
    CHECK(b.side_effect(old).ok());
    CHECK(b.output(output).ok());
    if (cycle)
      CHECK(b.after(old, write).ok());
    auto& scratch = caors::thread_scratch();
    caors::arena_scope outer(scratch);
    caors::vector<int> sentinel(8, 42, scratch);
    const auto before = scratch.statistics().bytes_in_use;
    auto plan = std::move(b).finish().value().compile();
    CHECK(scratch.statistics().bytes_in_use == before);
    caors::vector<int> overwrite(4096, -1, scratch);
    CHECK(sentinel.back() == 42);
    if (cycle) {
      CHECK(plan.error() == issue::cycle);
      continue;
    }
    REQUIRE(plan.ok());
    auto& p = plan.value();
    REQUIRE(p.order().size() == 2);
    CHECK(p.order()[0] == "old");
    CHECK(p.order()[1] == "write");
    REQUIRE(p.culled().size() == 1);
    CHECK(p.culled()[0] == "dead");
    auto reasons = p.pass_decisions();
    REQUIRE(reasons.size() == 3);
    CHECK(reasons[0].reason == pass_reason::output);
    CHECK(reasons[1].reason == pass_reason::side_effect);
    CHECK(reasons[2].name == "dead");
    CHECK(reasons[2].reason == pass_reason::ordering_only);
    REQUIRE(p.dependencies().size() == 1);
    CHECK_FALSE(p.dependencies()[0].data);
    CHECK(p.validate_recording().error() == issue::invalid_pass);
  }
}
TEST_CASE("计划保活只移动数据，编译不调用，重复录制核对范围和承诺", "[graph]") {
  for (unsigned bytes : {4u, 8u, 12u}) {
    auto token = std::make_shared<int>(0);
    std::weak_ptr<int> weak = token;
    int calls = 0;
    {
      auto build = [&]() {
        builder b;
        auto v = b.create_buffer("x", 16, both).value();
        auto p = b.add_pass("clear").value();
        auto out = b.write(p, v, discard, buffer_range{4, 8}, full).value();
        auto fn = [out, bytes, &calls, keep = std::move(token)](const auto& offset, recorder& r) {
          ++calls;
          ++*keep;
          r.clear_buffer(out, {*offset, bytes});
        };
        REQUIRE(b.record(p, std::make_unique<unsigned>(4), std::move(fn)).ok());
        CHECK(b.record(p, out, [](const version&, recorder&) {}).failed());
        CHECK(b.output(out).ok());
        return std::move(b).finish().value().compile().value();
      };
      auto plan = build();
      CHECK(calls == 0);
      REQUIRE_FALSE(weak.expired());
      for (unsigned i = 0; i < 2; ++i) {
        auto result = plan.validate_recording();
        if (bytes == 8)
          CHECK(result.ok());
        else
          CHECK(result.error() == (bytes == 4 ? issue::uninitialized : issue::undeclared_access));
      }
      CHECK(calls == 2);
    }
    CHECK(weak.expired());
  }
}
TEST_CASE("不透明通道同时校验两个输出的格式、尺寸和初始化", "[graph]") {
  for (unsigned mode = 0; mode < 5; ++mode) {
    builder b;
    auto pass = b.add_pass("opaque").value();
    auto output = [&](const char* name, gpu::texture_format format, unsigned width) {
      auto before =
          b.create_texture(name, {width, 4, 1, 1, format, gpu::texture_usage::render_attachment})
              .value();
      return b.write(pass, before, discard, {}, full).value();
    };
    auto color = output("color", gpu::texture_format::rgba8_unorm, 4);
    auto depth = output(
        "depth", mode == 2 ? gpu::texture_format::rgba8_unorm : gpu::texture_format::depth32_float,
        mode == 1 ? 8u : 4u);
    REQUIRE(b.record(pass, mode, [color, depth](unsigned m, recorder& r) {
               if (m == 3) {
                 r.clear_texture(color);
                 r.clear_texture(depth);
               } else if (m == 4)
                 r.draw_opaque(depth, color, {});
               else
                 r.draw_opaque(color, depth, {});
             }).ok());
    REQUIRE(b.output(color).ok());
    REQUIRE(b.output(depth).ok());
    auto ok = std::move(b).finish().value().compile().value().validate_recording().ok();
    CHECK(ok == (mode == 0));
  }
}
TEST_CASE("窗口全屏输出必须声明采样输入并提供有效管线", "[graph]") {
  for (bool declared : {false, true}) {
    builder b;
    auto source = b.import_texture("source", {4, 4, 1, 1, {}, gpu::texture_usage::sampled}).value();
    auto pass = b.add_pass("surface").value();
    REQUIRE(b.side_effect(pass).ok());
    auto other = b.import_texture("other", {4, 4, 1, 1, {}, gpu::texture_usage::sampled}).value();
    REQUIRE(b.read(pass, declared ? source.initial() : other.initial()).ok());
    REQUIRE(b.record(pass, source.initial(), [](const version& v, recorder& r) {
               r.draw_to_surface(v, {}, {}, {});
             }).ok());
    auto graph = std::move(b).finish();
    REQUIRE(graph.ok());
    auto plan = graph.value().compile();
    REQUIRE(plan.ok());
    auto result = plan.value().validate_recording();
    REQUIRE(result.failed());
    CHECK(result.error() == (declared ? issue::recording_failed : issue::undeclared_access));
  }
}
} // namespace granit::render_graph
