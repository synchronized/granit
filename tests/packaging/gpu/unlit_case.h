// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "portable.h"
#include <cstdio>
#include <cstdlib>
#include <granit/rendering/opaque.h>
#include <granit/rendering/unlit.h>

namespace unlit_test {
namespace rd = granit::rendering;
namespace rg = granit::render_graph;
namespace gpu = granit::gpu;
#define UNLIT_CHECK(expr)                                                                          \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "unlit failed at %d: %s\n", __LINE__, #expr);                           \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

// 宿主工具已逐项比较两种目标的实际布局。制品携带原始逻辑名称。
inline gpu::shader_library library() {
  constexpr auto stage = gpu::shader_stage::fragment;
  gpu::shader_binding bindings[] = {{0, 0, gpu::binding_kind::uniform_buffer, stage, 48}};
  gpu::shader_member members[] = {{"base_color", 0, 0, 0, 16, 16},
                                  {"emission_metallic", 0, 0, 16, 16, 16},
                                  {"surface_factors", 0, 0, 32, 16, 16}};
  gpu::reflected_entry entries[] = {{"main", stage, bindings, members}};
  gpu::reflected_entry vertex[] = {{"main", gpu::shader_stage::vertex}};
  auto info = gpu::shader_reflection::create(entries).value();
#ifdef __EMSCRIPTEN__
  auto distant = gpu::shader_code::wgsl(portable::distant_text);
  auto vs = gpu::shader_code::wgsl(portable::triangle_text);
  auto base = gpu::shader_code::wgsl(portable::unlit_text);
  auto custom = gpu::shader_code::wgsl(portable::custom_text);
#else
  auto distant = gpu::shader_code::validated_spirv(portable::distant_words);
  auto vs = gpu::shader_code::validated_spirv(portable::triangle_words);
  auto base = gpu::shader_code::validated_spirv(portable::unlit_words);
  auto custom = gpu::shader_code::validated_spirv(portable::custom_words);
#endif
  gpu::shader_artifact artifacts[] = {
      {"triangle", vs, gpu::shader_reflection::create(vertex).value()},
      {"distant", distant, gpu::shader_reflection::create(vertex).value()},
      {"unlit", base, info},
      {"custom", custom, info}};
  return gpu::shader_library::load(artifacts).value();
}
struct download {
  rd::key<rg::version> input;
  rd::readiness prepare(const rd::feature_input& ctx) const {
    return ctx.inputs.get(input) ? rd::readiness::ready : rd::readiness::missing_input;
  }
  bool build(const rd::feature_input& ctx, rd::blackboard&, rg::builder& graph) const {
    auto src = *ctx.inputs.get(input);
    auto read = graph.add_pass("readback").value();
    return graph.read(read, src).ok() && graph.side_effect(read).ok() &&
           graph.record(read, src, [](const auto& v, rg::recorder& r) { r.read_texture(v); }).ok();
  }
};
class scenario {
  unsigned round_{};
  std::vector<rd::material> surfaces_;
  std::optional<rd::opaque_request> opaque_;
  std::optional<rd::material_instance> edited_;
  std::optional<rd::prepared_material> pending_;
  std::optional<rd::unlit_request> preparing_;
  std::optional<rg::execution> execution_;
  std::optional<gpu::readback> result_;
  static constexpr auto format = gpu::texture_format::rgba8_unorm;

public:
  bool advance(gpu::device& device) {
    if (round_ == 5)
      return true;
    if (result_) {
      auto bytes = result_->status();
      if (!bytes)
        return false;
      UNLIT_CHECK(bytes->ok());
      auto data = bytes->value().bytes.view();
      UNLIT_CHECK(data.size() == 32 * 16 * 4);
      auto pixel = data.subspan((32 * 12 + 8) * 4, 4);
      // 默认红色，自定义重排为半强度绿色。两者都应叠加蓝色自发光。
      bool green = round_ == 1 || round_ == 4;
      UNLIT_CHECK(pixel[0] == std::byte(green ? 0 : 255));
      UNLIT_CHECK(pixel[1] == std::byte(green ? 128 : 0));
      UNLIT_CHECK(pixel[2] == std::byte{64} && pixel[3] == std::byte{255});
      UNLIT_CHECK(data[3] == std::byte{0});
      result_.reset();
      ++round_;
      if (round_ == 5)
        surfaces_.clear();
      return round_ == 5;
    }
    if (execution_) {
      auto ready = execution_->poll(device);
      UNLIT_CHECK(ready.ok());
      if (!ready.value())
        return false;
      auto receipt = execution_->submit(device).value();
      UNLIT_CHECK(receipt.status == gpu::submit_status::accepted && receipt.download);
      result_ = receipt.download;
      execution_.reset();
      return false;
    }
    auto execute = [&](auto pass, auto key) {
      rd::pipeline_definition recipe;
      recipe.add(rd::requirement::required, [pass](const auto&) { return pass; });
      recipe.add(rd::requirement::required, [key](const auto&) { return download{key}; });
      auto runtime = recipe.instantiate(device).value();
      rd::frame frame{1, 1, 1, 32, 16, gpu::texture_format::bgra8_unorm};
      UNLIT_CHECK(runtime.build(device, frame).error().reason == rd::readiness::unavailable);
      frame.format = format;
      auto built = runtime.build(device, frame).value();
      UNLIT_CHECK(built.plan.order().size() == 2);
      execution_.emplace(std::move(built.plan));
      UNLIT_CHECK(execution_->begin(device).ok());
    };
    if (round_ >= 2) {
      if (!opaque_) {
        // 两种绘制顺序都应留下近处颜色，再交换远近物体的材质。
        unsigned near_id = round_ == 4 ? 1u : 0u;
        rd::opaque_item items[] = {{surfaces_[near_id], library(), "triangle"},
                                   {surfaces_[1 - near_id], library(), "distant"}};
        if (round_ == 3)
          std::swap(items[0], items[1]);
        opaque_ = rd::opaque_request::begin(device, items, format).value();
      }
      auto done = opaque_->try_take(device);
      if (!done)
        return false;
      UNLIT_CHECK(done->ok());
      execute(done->value(), done->value().color());
      opaque_.reset();
      return false;
    }
    if (preparing_) {
      auto ready = preparing_->try_take(device);
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      auto pass = std::move(*ready).value();
      preparing_.reset();
      execute(pass, pass.output());
      return false;
    }
    if (!pending_) {
      using schema = rd::standard_surface;
      edited_.emplace(schema::create(library(), round_ ? "custom" : "unlit").value());
      UNLIT_CHECK(edited_->set(schema::base_color, rd::float4{1, 0, 0, 1}).ok());
      UNLIT_CHECK(edited_->set(schema::emission_metallic, rd::float4{0, 0, 64.f / 255.f, 0}).ok());
      UNLIT_CHECK(
          edited_->set(schema::surface_factors, rd::float4{1, 128.f / 255.f, 1, 0.5f}).ok());
      pending_ = edited_->prepare(device).value();
    }
    auto ready = pending_->poll(device);
    UNLIT_CHECK(ready.ok());
    if (!ready.value())
      return false;
    UNLIT_CHECK(edited_->publish(device, std::move(*pending_)).ok());
    surfaces_.push_back(edited_->current(device).value());
    preparing_ = rd::unlit_request::begin(device, edited_->current(device).value(), library(),
                                          "triangle", "main", format)
                     .value();
    pending_.reset();
    edited_.reset();
    return false;
  }
};
#undef UNLIT_CHECK
} // namespace unlit_test
