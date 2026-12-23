// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <catch2/catch_test_macros.hpp>
#include <granit/render_graph/graph.h>
#include <string>

namespace granit::render_graph {
TEST_CASE("绘制记录复制输入槽位且不借用原数组", "[graph]") {
  gpu::bind_group_ref refs[4]{};
  CHECK(draw_bindings{}.groups().empty());
  for (unsigned n : {1u, 2u, 4u}) {
    opaque_draw draw{};
    draw.inputs = draw_bindings(std::span(refs).first(n));
    auto copy = draw;
    REQUIRE(copy.inputs.groups().size() == n);
    CHECK(draw.inputs.groups().data() != refs);
    CHECK(copy.inputs.groups().data() != draw.inputs.groups().data());
    draw.inputs = {};
    CHECK(copy.inputs.groups().size() == n);
  }
}

TEST_CASE("图定义拒绝空访问、无效描述及重名，失败后可修正", "[graph]") {
  builder b;
  CHECK(std::move(b).finish().failed());
  constexpr auto usage = gpu::buffer_usage::copy_src;
  CHECK(b.import_buffer("a", 0, usage).failed());
  CHECK(b.import_buffer("a", 64, {}).failed());
  CHECK(b.import_texture("a", {8, 8, 1, 5, {}, gpu::texture_usage::sampled}).failed());
  std::string name = "a";
  auto slot_a = b.import_buffer(name, 64, usage).value();
  name[0] = 'b';
  CHECK(b.import_texture("a", {8, 8, 1, 4, {}, gpu::texture_usage::sampled}).failed());
  CHECK(b.add_pass("").failed());
  CHECK(b.add_pass(std::string_view("a\0b", 3)).failed());
  auto p = b.add_pass("read").value();
  CHECK(b.add_pass("read").failed());
  CHECK(std::move(b).finish().failed());
  CHECK(b.read(p, slot_a.initial()).ok());
  CHECK(std::move(b).finish().ok());
  CHECK(b.add_pass("late").failed());
  CHECK(std::move(b).finish().failed());
}
TEST_CASE("逻辑写只从末版派生，旧读不依赖声明顺序", "[graph]") {
  builder b, other;
  auto usage = gpu::buffer_usage::storage;
  auto v = b.import_buffer("a", 64, usage).value().initial();
  auto foreign = other.import_buffer("a", 64, usage).value().initial();
  auto update = b.add_pass("update").value();
  auto produce = b.add_pass("produce").value();
  CHECK(b.read(other.add_pass("update").value(), v).failed());
  CHECK(b.read(update, foreign).failed());
  CHECK(b.read(update, {}).failed());
  CHECK(b.read({}, v).failed());
  auto next = b.write(produce, v, write_mode::discard, {}, coverage::full).value();
  CHECK(b.read(produce, next).error() == issue::conflicting_access);
  CHECK(b.write(update, v, write_mode::preserve).error() == issue::stale_version);
  CHECK(b.write(update, next, static_cast<write_mode>(42)).failed());
  auto final_version = b.write(update, next, write_mode::preserve).value();
  CHECK(b.read(b.add_pass("old").value(), v).ok());
  CHECK(b.read(b.add_pass("new").value(), final_version).ok());
  auto moved = std::move(b);
  CHECK(b.read(update, next).failed());
  CHECK(std::move(moved).finish().ok());
}
TEST_CASE("带深度的图层要求两份保留附件及相同尺寸", "[graph]") {
  auto record = [](write_mode c, write_mode z, unsigned width, gpu::texture_format depth) {
    builder b;
    auto usage = gpu::texture_usage::render_attachment;
    auto first =
        b.import_texture("color", {8, 4, 1, 1, gpu::texture_format::rgba8_unorm, usage}).value();
    auto second = b.import_texture("depth", {width, 4, 1, 1, depth, usage}).value();
    auto p = b.add_pass("overlay").value();
    auto color = b.write(p, first.initial(), c, {}, coverage::full).value();
    auto depth_out = b.write(p, second.initial(), z, {}, coverage::full).value();
    REQUIRE(b.record(p, std::pair{color, depth_out}, [](const auto& pair, recorder& r) {
               r.draw_layer(pair.first, gpu::texture_format::rgba8_unorm, 8, 4, {}, pair.second);
             }).ok());
    REQUIRE(b.output(color).ok());
    auto plan = std::move(b).finish().value().compile().value();
    return plan.validate_recording().ok();
  };
  using enum write_mode;
  constexpr auto d = gpu::texture_format::depth32_float;
  CHECK(record(preserve, preserve, 8, d));
  CHECK_FALSE(record(preserve, discard, 8, d));
  CHECK_FALSE(record(discard, preserve, 8, d));
  CHECK_FALSE(record(preserve, preserve, 4, d));
  CHECK_FALSE(record(preserve, preserve, 8, gpu::texture_format::rgba8_unorm));
}
} // namespace granit::render_graph
