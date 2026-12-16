// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "portable.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/rendering/canvas.h>
#include <granit/rendering/debug_draw.h>
#include <granit/rendering/forward.h>
#include <granit/rendering/picking.h>
#include <granit/rendering/post.h>
#include <granit/rendering/text.h>
#include <granit/rendering/unlit.h>
#include <numbers>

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
  gpu::shader_binding lit_bindings[] = {bindings[0],
                                        {0, 1, gpu::binding_kind::uniform_buffer, stage, 1040}};
  gpu::shader_member lit_fields[] = {
      members[0], members[1], members[2], {"rows", 0, 1, 0, 16, 16, 16, 65}};
  gpu::reflected_entry lit_entries[] = {{"main", stage, lit_bindings, lit_fields}};
  auto lit_info = gpu::shader_reflection::create(lit_entries).value();
  gpu::shader_binding extended[] = {lit_bindings[0],
                                    lit_bindings[1],
                                    {0, 2, gpu::binding_kind::uniform_buffer, stage, 320},
                                    {0, 3, gpu::binding_kind::texture_2d, stage},
                                    {0, 4, gpu::binding_kind::texture_2d, stage},
                                    {0, 5, gpu::binding_kind::texture_2d, stage},
                                    {0, 6, gpu::binding_kind::texture_2d, stage}};
  gpu::shader_member fields[] = {
      members[0], members[1], members[2], lit_fields[3], {"rows", 0, 2, 0, 16, 16, 16, 20}};
  gpu::reflected_entry shadow_entry[] = {{"main", stage, extended, fields}},
                       cast_entry[] = {{"main", stage}};
  auto env_info = [&](bool mesh_input, bool shadow) {
    std::vector<gpu::shader_binding> bs;
    std::vector<gpu::shader_member> ms;
    if (mesh_input) {
      bs.assign(extended, extended + (shadow ? 7 : 2));
      ms.assign(fields, fields + (shadow ? 5 : 4));
    }
    bs.push_back({0, 7, gpu::binding_kind::uniform_buffer, stage, 96});
    bs.push_back({0, 8, gpu::binding_kind::texture_2d, stage});
    ms.push_back({"rows", 0, 7, 0, 16, 16, 16, 6});
    gpu::reflected_entry e[] = {{"main", stage, bs, ms}};
    return gpu::shader_reflection::create(e).value();
  };
#ifdef __EMSCRIPTEN__
  auto pick_vertex = gpu::shader_code::wgsl(portable::pick_vertex_text);
  auto canvas_world = gpu::shader_code::wgsl(portable::canvas_world_text);
  auto canvas_vertex = gpu::shader_code::wgsl(portable::canvas_vertex_text);
  auto canvas_image = gpu::shader_code::wgsl(portable::canvas_image_text);
  auto canvas_solid = gpu::shader_code::wgsl(portable::canvas_solid_text);
  auto fullscreen = gpu::shader_code::wgsl(portable::fullscreen_text);
  auto filmic = gpu::shader_code::wgsl(portable::filmic_text);
  auto fxaa = gpu::shader_code::wgsl(portable::fxaa_text);
  auto encode_srgb = gpu::shader_code::wgsl(portable::encode_srgb_text);
  auto sky_vertex = gpu::shader_code::wgsl(portable::sky_vertex_text);
  auto sky = gpu::shader_code::wgsl(portable::sky_text);
  auto ibl = gpu::shader_code::wgsl(portable::ibl_text);
  auto shadow_ibl = gpu::shader_code::wgsl(portable::shadow_ibl_text);
  auto forward_blend = gpu::shader_code::wgsl(portable::forward_blend_text);
  auto shadowed_blend = gpu::shader_code::wgsl(portable::shadowed_blend_text);
  auto ibl_blend = gpu::shader_code::wgsl(portable::ibl_blend_text);
  auto shadow_ibl_blend = gpu::shader_code::wgsl(portable::shadow_ibl_blend_text);
  auto cast = gpu::shader_code::wgsl(portable::cast_text);
  auto shadowed = gpu::shader_code::wgsl(portable::shadowed_text);
  auto distant = gpu::shader_code::wgsl(portable::distant_text);
  auto lit = gpu::shader_code::wgsl(portable::lit_text);
  auto mesh = gpu::shader_code::wgsl(portable::mesh_text);
  auto forward = gpu::shader_code::wgsl(portable::forward_text);
  auto vs = gpu::shader_code::wgsl(portable::triangle_text);
  auto base = gpu::shader_code::wgsl(portable::unlit_text);
  auto custom = gpu::shader_code::wgsl(portable::custom_text);
#else
  auto pick_vertex = gpu::shader_code::validated_spirv(portable::pick_vertex_words);
  auto canvas_world = gpu::shader_code::validated_spirv(portable::canvas_world_words);
  auto canvas_vertex = gpu::shader_code::validated_spirv(portable::canvas_vertex_words);
  auto canvas_image = gpu::shader_code::validated_spirv(portable::canvas_image_words);
  auto canvas_solid = gpu::shader_code::validated_spirv(portable::canvas_solid_words);
  auto fullscreen = gpu::shader_code::validated_spirv(portable::fullscreen_words);
  auto filmic = gpu::shader_code::validated_spirv(portable::filmic_words);
  auto fxaa = gpu::shader_code::validated_spirv(portable::fxaa_words);
  auto encode_srgb = gpu::shader_code::validated_spirv(portable::encode_srgb_words);
  auto sky_vertex = gpu::shader_code::validated_spirv(portable::sky_vertex_words);
  auto sky = gpu::shader_code::validated_spirv(portable::sky_words);
  auto ibl = gpu::shader_code::validated_spirv(portable::ibl_words);
  auto shadow_ibl = gpu::shader_code::validated_spirv(portable::shadow_ibl_words);
  auto forward_blend = gpu::shader_code::validated_spirv(portable::forward_blend_words);
  auto shadowed_blend = gpu::shader_code::validated_spirv(portable::shadowed_blend_words);
  auto ibl_blend = gpu::shader_code::validated_spirv(portable::ibl_blend_words);
  auto shadow_ibl_blend = gpu::shader_code::validated_spirv(portable::shadow_ibl_blend_words);
  auto cast = gpu::shader_code::validated_spirv(portable::cast_words);
  auto shadowed = gpu::shader_code::validated_spirv(portable::shadowed_words);
  auto distant = gpu::shader_code::validated_spirv(portable::distant_words);
  auto lit = gpu::shader_code::validated_spirv(portable::lit_words);
  auto mesh = gpu::shader_code::validated_spirv(portable::mesh_words);
  auto forward = gpu::shader_code::validated_spirv(portable::forward_words);
  auto vs = gpu::shader_code::validated_spirv(portable::triangle_words);
  auto base = gpu::shader_code::validated_spirv(portable::unlit_words);
  auto custom = gpu::shader_code::validated_spirv(portable::custom_words);
#endif
  gpu::shader_binding post_fields[] = {{0, 0, gpu::binding_kind::texture_2d, stage},
                                       {0, 1, gpu::binding_kind::uniform_buffer, stage, 16}};
  gpu::shader_member setting[] = {{"settings", 0, 1, 0, 16, 16, 16, 1}};
  gpu::reflected_entry post_entry[] = {{"main", stage, post_fields, setting}};
  gpu::shader_binding image_fields[] = {{0, 0, gpu::binding_kind::texture_2d, stage},
                                        {0, 1, gpu::binding_kind::sampler, stage}};
  gpu::reflected_entry image_entry[] = {{"main", stage, image_fields}};
  gpu::shader_artifact artifacts[] = {
      {"pick_vertex", pick_vertex, gpu::shader_reflection::create(vertex).value()},
      {"canvas_world", canvas_world, gpu::shader_reflection::create(vertex).value()},
      {"canvas_vertex", canvas_vertex, gpu::shader_reflection::create(vertex).value()},
      {"canvas_image", canvas_image, gpu::shader_reflection::create(image_entry).value()},
      {"canvas_solid", canvas_solid, gpu::shader_reflection::create(cast_entry).value()},
      {"fullscreen", fullscreen, gpu::shader_reflection::create(vertex).value()},
      {"filmic", filmic, gpu::shader_reflection::create(post_entry).value()},
      {"fxaa", fxaa, gpu::shader_reflection::create(post_entry).value()},
      {"encode_srgb", encode_srgb, gpu::shader_reflection::create(post_entry).value()},
      {"triangle", vs, gpu::shader_reflection::create(vertex).value()},
      {"distant", distant, gpu::shader_reflection::create(vertex).value()},
      {"mesh", mesh, gpu::shader_reflection::create(vertex).value()},
      {"sky_vertex", sky_vertex, gpu::shader_reflection::create(vertex).value()},
      {"sky", sky, env_info(false, false)},
      {"ibl", ibl, env_info(true, false)},
      {"shadow_ibl", shadow_ibl, env_info(true, true)},
      {"forward", forward, lit_info},
      {"forward_blend", forward_blend, lit_info},
      {"shadowed_blend", shadowed_blend, gpu::shader_reflection::create(shadow_entry).value()},
      {"ibl_blend", ibl_blend, env_info(true, false)},
      {"shadow_ibl_blend", shadow_ibl_blend, env_info(true, true)},
      {"cast", cast, gpu::shader_reflection::create(cast_entry).value()},
      {"shadowed", shadowed, gpu::shader_reflection::create(shadow_entry).value()},
      {"lit", lit, lit_info},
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
struct lighting_case {
  std::vector<rd::light> lights;
  int expected;
};
inline lighting_case illumination(unsigned index) {
  constexpr float power = 0.8f * std::numbers::pi_v<float>;
  constexpr rd::float3 red{1, 0, 0};
  const rd::directional_light sun{{0, 0, -2}, power, red};
  const rd::point_light point{{0, 0, 1}, power, {}, red};
  // 正入射粗糙度 1，非金属红通道系数 (0.96 + 0.04/4) / π，金属为 0.25 / π。
  switch (index) {
  case 29:
    return {{rd::directional_light{{0, 0, -2}, power * 4, red}}, 0};
  case 5:
    return {{sun}, 198};
  case 6:
    return {{rd::directional_light{{0, 0, 1}, power, red}}, 0};
  case 7:
    return {{point}, 198};
  case 8:
    return {{rd::point_light{{0, 0, 2}, power, {}, red}}, 49};
  case 9:
    return {{rd::point_light{{0, 0, 1}, power, 1, red}}, 0};
  case 10:
    return {{rd::spot_light{point, {0, 0, -1}}}, 198};
  case 11:
    return {{rd::spot_light{point, {1, 0, 0}}}, 0};
  case 12:
    return {{}, 0};
  case 13:
    return {
        {rd::point_light{{0, 0, 2}, power, {}, red}, rd::point_light{{0, 0, 2}, power, {}, red}},
        99};
  case 14:
    return {{rd::spot_light{point, {std::sqrt(7.f), 0, -3}, 0, std::numbers::pi_v<float> / 3}}, 49};
  default:
    return {{sun}, 51};
  }
}
class canvas_case {
  std::optional<rd::text_atlas> atlas_;
  std::optional<rd::glyph_upload> uploading_;
  std::optional<rd::canvas_request> letters_;
  std::optional<rd::canvas_layer> old_text_, new_text_;
  bool prepare_text(gpu::device& d) {
    bool first = round_ == 5;
    auto& output = first ? old_text_ : new_text_;
    if (output)
      return true;
    if (!atlas_)
      atlas_ = rd::text_atlas::create(d, {12, 6, 2}).value();
    if (!letters_) {
      rd::canvas_list list;
      rd::positioned_glyph run[] = {{{first ? 1u : 2u, 0}, {3, 4}, {1, 0, 0, 1}, 2},
                                    {{3, 0}, {7, 4}, {0, 1, 0, 1}, 2},
                                    {{2, 0}, {11, 4}, {0, 0, 1, 1}, 2}};
      auto glyphs = std::span(run).first(first ? 1 : 3);
      if (!uploading_) {
        std::array<std::byte, 19> bytes;
        bytes.fill(first ? std::byte{128} : std::byte{255});
        rd::glyph_bitmap data[] = {{{first ? 1u : 2u, 0}, 4, 4, -2, 4, 5, bytes},
                                   {{3, 0}, 4, 4, -2, 4, 5, bytes}};
        uploading_ = atlas_->upload(d, std::span(data).first(first ? 1 : 2)).value();
        UNLIT_CHECK(atlas_->append_to(list, glyphs).error().reason == rd::text_issue::missing);
        if (!first) {
          rd::positioned_glyph old[] = {{{1, 0}, {3, 4}}};
          UNLIT_CHECK(atlas_->append_to(list, old).ok());
        }
        return false;
      }
      auto done = uploading_->try_take(d);
      if (!done)
        return false;
      UNLIT_CHECK(done->ok());
      uploading_.reset();
      UNLIT_CHECK(atlas_->append_to(list, glyphs, rd::canvas_rect{0, 0, 16, 3}).ok());
      UNLIT_CHECK(list.batch_count() == glyphs.size());
      letters_ = rd::canvas_request::begin(d, library(), format, {{0, 0}, {16, 16}}, list).value();
    }
    auto built = letters_->try_take(d);
    if (!built)
      return false;
    UNLIT_CHECK(built->ok());
    output = std::move(*built).value();
    letters_.reset();
    if (!first)
      atlas_.reset();
    return true;
  }
  static constexpr auto format = gpu::texture_format::rgba8_unorm;
  std::optional<gpu::texture_request> texture_;
  gpu::texture image_;
  std::optional<gpu::texture_view_request> pending_;
  gpu::texture_view view_;
  std::optional<gpu::sampler_request> sampling_;
  gpu::sampler sampler_;
  std::optional<rd::canvas_request> request_;
  std::optional<rd::canvas_layer> empty_, layer_;
  std::optional<rg::execution> execution_;
  std::optional<gpu::readback> result_;
  unsigned round_ = 0;

public:
  bool advance(gpu::device& d) {
    if (round_ == 8)
      return true;
    if (round_ >= 5 && !prepare_text(d))
      return false;
    constexpr rd::canvas_viewport viewport{{10, 20}, {16, 16}};
    if (!texture_) {
      texture_ = d.request_texture(
          {1, 1, 1, 1, format, gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
      sampling_ = d.request_sampler();
      return false;
    }
    if (!pending_) {
      auto ready = texture_->try_take();
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      image_ = std::move(*ready).value();
      pending_ = d.request_texture_view(image_.ref(), {0, 1, 0, 1});
      auto batch = d.create_upload_batch().value();
      std::byte pixel[] = {std::byte{}, std::byte{255}, std::byte{}, std::byte{255}};
      UNLIT_CHECK(batch.upload_texture(image_.ref(), {0, 0, 0, 0, 1, 1}, {0, 4}, pixel).ok());
      auto cmd = std::move(batch).finish().value();
      UNLIT_CHECK(d.default_queue().submit(cmd).status == gpu::submit_status::accepted);
    }
    if (!empty_) {
      auto req = rd::canvas_request::begin(d, library(), format, viewport, {}).value();
      empty_ = req.try_take(d)->value();
      UNLIT_CHECK(req.try_take(d)->error() == rd::material_issue::stale);
    }
    if (!request_) {
      if (sampling_) {
        auto sampler = sampling_->try_take();
        if (!sampler)
          return false;
        UNLIT_CHECK(sampler->ok());
        sampler_ = std::move(*sampler).value();
        sampling_.reset();
      }
      auto view = pending_->try_take();
      if (!view)
        return false;
      UNLIT_CHECK(view->ok());
      view_ = std::move(*view).value();
      rd::canvas_list list;
      UNLIT_CHECK(list.fill_rect({10, 20, 8, 16}, {1, 0, 0, 1}).ok());
      rd::canvas_state state{view_.ref(), sampler_.ref(), rd::canvas_rect{12.2f, 22.2f, 3.2f, 4.f}};
      UNLIT_CHECK(list.fill_rect({10, 20, 16, 16}, {1, 1, 1, .5f}, state).ok());
      UNLIT_CHECK(list.fill_rect({24, 20, 2, 16}, {0, 0, 1, 1}).ok());
      rd::debug_list debug{2};
      rd::debug_point a{{18, 30}, {1, 1, 0, 1}}, b{{24, 30}, {1, 1, 0, 1}},
          c{{18, 34}, {1, 1, 0, 1}};
      rd::screen_primitive shapes[] = {rd::screen_line{a, b, 2}, rd::screen_triangle{a, b, c}};
      UNLIT_CHECK(debug.append(shapes).ok());
      UNLIT_CHECK(debug.append_screen_to(list, rd::canvas_rect{18, 28, 4, 8}).ok());
      debug.clear();
      UNLIT_CHECK(rd::canvas_request::begin(d, library(), format, {}, list).failed());
      UNLIT_CHECK(rd::canvas_request::begin(d, library(), format, viewport, list, 0).error() ==
                  rd::material_issue::allocation_failed);
      request_ = rd::canvas_request::begin(d, library(), format, viewport, list).value();
      list.clear();
    }
    if (!layer_) {
      auto done = request_->try_take(d);
      if (!done)
        return false;
      UNLIT_CHECK(done->ok());
      layer_ = std::move(*done).value();
      view_.reset();
      sampler_.reset();
      image_.reset();
    }
    unsigned size = round_ == 1 ? 20 : round_ == 2 ? 32 : 16;
    if (result_) {
      auto done = result_->status();
      if (!done)
        return false;
      UNLIT_CHECK(done->ok());
      auto bytes = done->value().bytes.view();
      UNLIT_CHECK(bytes.size() == size * size * 4);
      auto check = [&](unsigned x, unsigned y, int r, int g, int b, int a) {
        int expected[] = {r, g, b, a};
        for (unsigned i = 0; i < 4; ++i) {
          auto actual = std::to_integer<int>(bytes[(y * size + x) * 4 + i]);
          if (std::abs(actual - expected[i]) > 1)
            std::fprintf(stderr, "canvas %u (%u,%u) [%u] %d vs %d\n", round_, x, y, i, actual,
                         expected[i]);
          UNLIT_CHECK(std::abs(actual - expected[i]) <= 1);
        }
      };
      if (round_ >= 5) {
        int coverage = round_ == 6 ? 255 : 128;
        check(2, 2, coverage, 0, 0, coverage);
        check(2, 3, 0, 0, 0, 0);
        check(4, 2, 0, 0, 0, 0);
        if (round_ == 6) {
          check(6, 2, 0, 255, 0, 255);
          check(10, 2, 0, 0, 255, 255);
        }
      } else if (round_ == 4)
        check(0, 0, 0, 0, 0, 0);
      else {
        unsigned lo = size == 32 ? 4 : 2, hi = size == 32 ? 11 : size == 20 ? 7 : 6;
        check(lo - 1, lo, 255, 0, 0, 255);
        check(lo, lo, 127, 128, 0, 255);
        check(hi - 1, lo, 127, 128, 0, 255);
        check(hi, lo, 255, 0, 0, 255);
        check(lo, size - 1, 255, 0, 0, 255);
        check(size - 1, 0, 0, 0, 255, 255);
        check(size * 3 / 4, 0, 0, 0, 0, 0);
        if (size == 16) {
          check(9, 9, 255, 255, 0, 255);
          check(8, 12, 255, 255, 0, 255);
          check(12, 9, 0, 0, 0, 0);
        }
      }
      result_.reset();
      return ++round_ == 8;
    }
    if (execution_) {
      auto ready = execution_->poll(d);
      UNLIT_CHECK(ready.ok());
      if (!ready.value())
        return false;
      auto sent = execution_->submit(d).value();
      UNLIT_CHECK(sent.status == gpu::submit_status::accepted && sent.download);
      result_ = sent.download;
      execution_.reset();
      return false;
    }
    rd::pipeline_definition recipe;
    auto base = round_ == 6   ? *new_text_
                : round_ >= 5 ? *old_text_
                : round_ >= 3 ? *empty_
                              : *layer_;
    auto key = base.color();
    recipe.add(rd::requirement::required, [base](const auto&) { return base; });
    if (round_ == 3) {
      for (auto layer : {*layer_, *empty_}) {
        auto over = layer.over(key);
        key = over.color();
        recipe.add(rd::requirement::required, [over](const auto&) { return over; });
      }
    }
    recipe.add(rd::requirement::required, [key](const auto&) { return download{key}; });
    auto runtime = recipe.instantiate(d).value();
    rd::frame frame{1, 1, 1, size, size, format};
    rd::blackboard board;
    UNLIT_CHECK(layer_->over(key).prepare({d, frame, board, {}}) == rd::readiness::missing_input);
    auto built = runtime.build(d, frame);
    UNLIT_CHECK(built.ok());
    execution_.emplace(std::move(built.value().plan));
    UNLIT_CHECK(execution_->begin(d).ok());
    return false;
  }
};
class pick_case {
  rd::scene world_{1};
  rd::scene peer_{1};
  std::vector<rd::pick_request> jobs_;
  rd::object_id expected_{};
  rd::object replacement_;
  unsigned step_{};

public:
  void start(gpu::device& d, const std::vector<rd::object>& layers,
             const caors::math::frustum& clip) {
    // 左侧为玻璃、已裁掉的遮罩和远近两个实体，右侧只有玻璃。重复远端实例使编号跨字节。
    auto solid = layers[4];
    solid.world[3][0] = -.5f;
    solid.world[3][1] = .5f;
    solid.bounds = caors::math::sphere{{-.5f, .5f, .5f}, .25f};
    auto far = solid;
    far.world[3][2] = .9f;
    far.bounds = caors::math::sphere{{-.5f, .5f, .9f}, .25f};
    std::vector<rd::object> items(256, far);
    for (unsigned i : {0u, 2u, 3u}) {
      auto item = layers[i];
      item.world[3][1] = .5f;
      item.bounds = caors::math::sphere{{item.world[3][0], .5f, item.world[3][2]}, .25f};
      items.push_back(item);
    }
    auto part = solid.levels[0].resident->primitives()[0];
    rd::primitive pair[] = {part, part};
    solid.levels[0].resident = rd::mesh::create(d, pair, 1).value();
    items.push_back(solid);
    replacement_ = solid;
    expected_ = world_.replace({1, 0}, items).value().back();
    rd::view view;
    UNLIT_CHECK(view.consume(world_.publish().value(), clip, {0, 0, 10}).ok());
    auto list = rd::draw_list::collect(d, view).value();
    rd::view shifted;
    caors::math::frustum left = {{{1, 0, 0}, 2},  {{-1, 0, 0}, 0}, {{0, 1, 0}, 1},
                                 {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
    UNLIT_CHECK(shifted.consume(*view.source(), left, {-1, 0, 10}).ok());
    auto alternate = rd::draw_list::collect(d, shifted).value();
    auto start = [&](rd::pick_point point, float offset = 0) {
      caors::math::mat4_t<float> vp{1.f};
      vp[3][0] = offset;
      return rd::pick_request::begin(d, library(), offset == 0 ? list : alternate, vp, {32, 16},
                                     point);
    };
    UNLIT_CHECK(start({32, 0}).error() == rd::pick_issue::invalid_parameter);
    UNLIT_CHECK(start({0, 16}).failed());
    jobs_.push_back(start({8, 4}).value());
    jobs_.push_back(start({24, 4}, 1).value());
    jobs_.push_back(start({24, 4}).value());
    jobs_.push_back(start({31, 15}).value());
    jobs_.push_back(start({8, 4}).value());
    jobs_.push_back(start({8, 4}).value());
    jobs_.push_back(start({8, 4}).value());
    auto abandoned = start({0, 0}).value();
    UNLIT_CHECK(!abandoned.try_take(d, world_));
  }
  bool advance(gpu::device& d) {
    if (step_ == jobs_.size())
      return true;
    // 同时推进两份不同相机的请求，后续按序校验晚到回读。
    if (step_ == 0 && !second_) {
      auto ready = jobs_[1].try_take(d, world_);
      if (ready) {
        UNLIT_CHECK(ready->ok() && ready->value() == expected_);
        second_ = true;
      }
    }
    if (step_ == 1 && second_) {
      ++step_;
      return false;
    }
    auto& job = jobs_[step_];
    auto hit = job.try_take(d, step_ == 4 ? peer_ : world_);
    if (!hit)
      return false;
    if (step_ < 2)
      UNLIT_CHECK(hit->ok() && hit->value() == expected_);
    else if (step_ < 4)
      UNLIT_CHECK(hit->ok() && !hit->value());
    else
      UNLIT_CHECK(hit->failed() && hit->error() == rd::pick_issue::stale_object);
    UNLIT_CHECK(job.try_take(d, world_)->error() == rd::pick_issue::consumed);
    if (step_ == 4) {
      rd::change changes[] = {{rd::operation::remove, expected_},
                              {rd::operation::create, {}, replacement_}};
      auto ids = world_.apply({1, 1}, changes);
      UNLIT_CHECK(ids.ok() && ids.value().front() != expected_);
    }
    if (step_ == 5)
      UNLIT_CHECK(world_.replace({2, 0}, {&replacement_, 1}).ok());
    ++step_;
    return false;
  }

private:
  bool second_{};
};
class scenario {
  std::optional<pick_case> picking_;
  canvas_case canvas_;
  std::optional<rd::debug_request> pending_debug_;
  std::optional<rd::debug_layer> debug_;
  bool prepare_debug(gpu::device& d) {
    if (!pending_debug_) {
      rd::debug_list list(3);
      rd::world_point a{{-2, -.1875f, .9f}, {1, .25f, 1, 1}}, b{{2, -.1875f, .9f}, {1, .25f, 1, 1}};
      rd::world_point l{{.25f, 0, .9f}, {0, 1, 0, 1}}, r{{.75f, 0, .9f}, {0, 1, 0, 1}},
          t{{.5f, .25f, .9f}, {0, 1, 0, 1}};
      rd::world_primitive primitives[] = {
          rd::world_line{a, b, 1}, rd::world_triangle{l, r, t, rd::visibility::always},
          rd::world_line{{{-1, -.8125f, -1}, {1, 0, 0, 1}}, {{1, -.8125f, 1}, {0, 0, 1, 1}}, 1}};
      UNLIT_CHECK(list.append(primitives).ok());
      caors::math::mat4_t<float> vp{1.f};
      UNLIT_CHECK(rd::debug_request::begin(d, library(), list, vp, {32, 16}, format, 479).error() ==
                  rd::material_issue::allocation_failed);
      pending_debug_ =
          rd::debug_request::begin(d, library(), list, vp, {32, 16}, format, 480).value();
      list.clear();
    }
    auto ready = pending_debug_->try_take(d);
    if (!ready)
      return false;
    UNLIT_CHECK(ready->ok());
    debug_ = std::move(*ready).value();
    UNLIT_CHECK(pending_debug_->try_take(d)->error() == rd::material_issue::stale);
    pending_debug_.reset();
    return true;
  }
  unsigned round_{};
  std::optional<rd::post_request> post_request_;
  std::optional<rd::post_filter> mapper_, fxaa_, srgb_;
  std::optional<gpu::texture_request> pending_hdr_;
  gpu::texture hdr_;
  std::optional<gpu::texture_view_request> pending_view_;
  bool transfer_hdr(gpu::device& d) {
    if (!pending_hdr_) {
      pending_hdr_ = d.request_texture({3, 2, 1, 1, gpu::texture_format::rgba16_float,
                                        gpu::texture_usage::sampled | gpu::texture_usage::copy_src |
                                            gpu::texture_usage::copy_dst});
      return false;
    }
    if (!pending_view_) {
      auto ready = pending_hdr_->try_take();
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      hdr_ = std::move(*ready).value();
      pending_view_ = d.request_texture_view(hdr_.ref(), {0, 1, 0, 1});
      return false;
    }
    auto view = pending_view_->try_take();
    if (!view)
      return false;
    UNLIT_CHECK(view->ok());
    auto batch = d.create_upload_batch().value();
    auto before = batch.remaining();
    std::byte src[56];
    for (unsigned i = 0; i < 56; ++i)
      src[i] = std::byte(i);
    gpu::texture_region area{0, 0, 0, 0, 3, 2};
    UNLIT_CHECK(batch.upload_texture(hdr_.ref(), area, {0, 23}, src).failed());
    UNLIT_CHECK(batch.upload_texture(hdr_.ref(), area, {0, 32}, std::span(src).first(55)).failed());
    UNLIT_CHECK(batch.upload_texture(hdr_.ref(), area, {0, 32}, src).ok());
    UNLIT_CHECK(before.bytes - batch.remaining().bytes == 48);
    auto upload = std::move(batch).finish().value();
    auto queue = d.default_queue();
    UNLIT_CHECK(queue.submit(upload).status == gpu::submit_status::accepted);
    auto encoder = d.create_command_encoder().value();
    UNLIT_CHECK(encoder.read_texture(view->value().ref()).ok());
    auto read = std::move(encoder).finish().value();
    result_ = queue.submit(read).download;
    UNLIT_CHECK(result_);
    return false;
  }
  std::vector<rd::material> surfaces_;
  std::optional<rd::opaque_request> opaque_;
  std::optional<rd::material_instance> edited_;
  std::optional<rd::prepared_material> pending_;
  std::optional<rd::unlit_request> preparing_;
  std::optional<rg::execution> execution_;
  std::optional<gpu::readback> result_;
  static constexpr auto format = gpu::texture_format::rgba8_unorm;
  std::optional<gpu::buffer_request> mesh_request_;
  rd::shadow_cache shadows_;
  std::optional<rd::shadow_maps> feature_;
  bool reuse_{};
  std::optional<rd::shadow_plan> plan_;
  std::optional<gpu::shader_library> shaders_;
  rd::draw_list receivers_;
  std::optional<rd::environment_request> upload_env_;
  std::optional<rd::environment_light> env_;
  std::optional<rd::opaque_request> sky_request_;
  std::optional<rd::forward_opaque> sky_;
  bool prepare_mesh(gpu::device& device) {
    // 用同一遮挡场景对照线性 LDR 和完整 HDR 管线的结果。
    const auto scene_case = round_ == 35 ? 22u : round_;
    const auto scene_format = round_ >= 31 ? gpu::texture_format::rgba16_float : format;
    if (scene_case >= 22 && scene_case < 26 && !env_) {
      if (!upload_env_) {
        std::vector<rd::float3> pixels(96, {0.5f, 0.5f, 0.5f});
        if (scene_case == 24) {
          std::fill_n(pixels.begin(), 16, rd::float3{0, 1, 1});
          std::fill_n(pixels.begin() + 16, 16, rd::float3{1, 0, 0});
        }
        auto baked = rd::environment_asset::bake(4, pixels, 64).value();
        upload_env_.emplace(device, rd::environment_asset::load(baked.bytes()).value());
      }
      auto ready = upload_env_->try_take(device);
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      env_ = rd::environment_light{ready->value(), 1, scene_case == 23 ? 0.5f : 1.f,
                                   scene_case == 24 ? std::numbers::pi_v<float> / 2 : 0};
      upload_env_.reset();
      caors::math::mat4_t<float> inv{1.f};
      auto bad = *env_;
      bad.lux = -1;
      UNLIT_CHECK(
          rd::opaque_request::begin_sky(device, scene_format, inv, library(), bad).failed());
      sky_request_ =
          rd::opaque_request::begin_sky(device, scene_format, inv, library(), *env_).value();
    }
    if (sky_request_) {
      auto sky = sky_request_->try_take(device);
      if (!sky)
        return false;
      UNLIT_CHECK(sky->ok());
      sky_ = std::move(*sky).value();
      sky_request_.reset();
    }
    auto sources = illumination(5).lights;
    rd::spot_light lamp{{{-0.5f, 0, 3}, 20, 5, {1, 0, 0}}, {0, 0, -1}, 0.45f, 0.65f};
    if (scene_case == 20)
      sources[0] = lamp;
    if (plan_) {
      auto maps = shadows_.poll(device);
      if (!maps)
        return false;
      UNLIT_CHECK(maps->ok());
      UNLIT_CHECK(shadows_.begin(device, *plan_, *shaders_).value() == reuse_);
      feature_ = maps->value();
      auto light = rd::forward_lighting::pack({0, 0, 3}, sources).value();
      caors::math::mat4_t<float> vp{1.f};
      UNLIT_CHECK(rd::opaque_request::begin_shadowed_scene(device, receivers_, scene_format, light,
                                                           vp, *shaders_, maps->value(), 1)
                      .failed());
      if (env_)
        opaque_ = rd::opaque_request::begin_environment_scene(
                      device, receivers_, scene_format, light, vp, *shaders_, *env_, &maps->value())
                      .value();
      else
        opaque_ = rd::opaque_request::begin_shadowed_scene(device, receivers_, scene_format, light,
                                                           vp, *shaders_, maps->value(), 0)
                      .value();
      if (scene_case == 20) {
        auto& source = *plan_->layers().front().casters.source();
        auto resized = rd::shadow_plan::spot(source, {0, 0, 3}, lamp, {64, 1}).value();
        UNLIT_CHECK(!shadows_.begin(device, resized, *shaders_).value());
        lamp.direction = {0, 1, 0};
        rd::light rotated[] = {lamp};
        auto changed = rd::forward_lighting::pack({0, 0, 3}, rotated).value();
        UNLIT_CHECK(rd::opaque_request::begin_shadowed_scene(
                        device, receivers_, scene_format, changed, vp, *shaders_, maps->value(), 0)
                        .failed());
      }
      if (scene_case == 19)
        return true;
      plan_.reset();
      shaders_.reset();
      receivers_ = {};
      shadows_.invalidate();
      UNLIT_CHECK(shadows_.poll(device)->error() == rd::material_issue::stale);
      return true;
    }
    constexpr auto usage =
        gpu::buffer_usage::vertex | gpu::buffer_usage::index | gpu::buffer_usage::copy_dst;
    if (!mesh_request_)
      mesh_request_ = device.request_buffer({88, usage});
    auto ready = mesh_request_->try_take();
    if (!ready)
      return false;
    UNLIT_CHECK(ready->ok());
    auto buffer = rd::geometry_buffer::adopt(device, std::move(*ready).value()).value();
    mesh_request_.reset();
    float vertices[] = {-0.28f, -0.35f, 0, 0, 0,     1, 0.28f, -0.35f, 0,
                        0,      0,      1, 0, 0.35f, 0, 0,     0,      1};
    std::uint16_t short_indices[] = {0, 0, 1, 2};
    std::uint32_t long_indices[] = {0, 0, 1, 2};
    auto upload = device.create_command_encoder().value();
    UNLIT_CHECK(upload.upload_buffer(buffer.ref(), 0, std::as_bytes(std::span(vertices))).ok());
    if (scene_case == 17)
      UNLIT_CHECK(
          upload.upload_buffer(buffer.ref(), 72, std::as_bytes(std::span(short_indices))).ok());
    if (scene_case >= 18)
      UNLIT_CHECK(
          upload.upload_buffer(buffer.ref(), 72, std::as_bytes(std::span(long_indices))).ok());
    auto cmd = std::move(upload).finish().value();
    UNLIT_CHECK(device.default_queue().submit(cmd).observer);
    rd::vertex_stream streams[] = {{buffer, 0, 24}};
    rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                    {1, 0, 12, rd::vertex_format::float3}};
    std::optional<rd::index_stream> indices;
    if (scene_case > 16)
      indices = rd::index_stream{
          buffer, 72, 4, scene_case == 17 ? rd::index_format::uint16 : rd::index_format::uint32};
    auto geo = rd::geometry::create(device, 3, streams, attrs, indices).value();
    rd::primitive parts[] = {{geo, indices ? 1u : 0u, 3, 0}};
    auto mesh = rd::mesh::create(device, parts, 1).value();
    std::vector<rd::object> objects(2);
    for (unsigned i = 0; i < 2; ++i) {
      auto& obj = objects[i];
      obj.world[3][0] = i ? 0.5f : -0.5f;
      obj.world[3][2] = 0.5f;
      obj.bounds = caors::math::sphere{{obj.world[3][0], 0, 0.5f}, 0.5f};
      obj.materials.push_back(surfaces_.front());
      obj.levels = {{0, mesh}};
    }
    if (scene_case >= 19 && scene_case < 25) {
      auto blocker = objects.front();
      blocker.world[3][2] = 2;
      if (scene_case == 21)
        blocker.world[3][0] = -0.60f;
      blocker.bounds = caors::math::sphere{{blocker.world[3][0], 0, 2}, 0.5f};
      objects.push_back(blocker);
    }
    if (scene_case >= 26) {
      auto layer = [&](unsigned id, float x, float z) {
        auto obj = objects[0];
        obj.world[3][0] = x;
        obj.world[3][2] = z;
        obj.bounds = caors::math::sphere{{x, 0, z}, .25f};
        obj.materials[0] = surfaces_[id];
        return obj;
      };
      std::vector<rd::object> stack{layer(3, -.5f, .25f),
                                    layer(4, -.5f, scene_case == 28 ? .25f : .75f),
                                    layer(5, -.5f, .1f), layer(3, .5f, .7f), layer(0, .5f, .5f)};
      if (scene_case == 27)
        std::swap(stack[0], stack[1]);
      objects = std::move(stack);
    }
    rd::scene scene(1);
    UNLIT_CHECK(scene.replace({1, 0}, objects).ok());
    rd::view camera;
    caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                 {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
    if (scene_case == 26)
      picking_.emplace().start(device, objects, clip);
    UNLIT_CHECK(camera.consume(scene.publish().value(), clip, {0, 0, 100}).ok());
    auto list = rd::draw_list::collect(device, camera).value();
    if (scene_case >= 26) {
      UNLIT_CHECK(list.packets().size() == 4);
      auto dark = rd::forward_lighting::pack({0, 0, 3}, {}).value();
      opaque_ = rd::opaque_request::begin_scene(device, list, scene_format, dark,
                                                caors::math::mat4_t<float>{1.f}, library())
                    .value();
      return true;
    }
    UNLIT_CHECK(list.batches(2).value().size() == 1);
    if (scene_case >= 19 && scene_case < 25) {
      UNLIT_CHECK(list.packets().size() == 2);
      receivers_ = std::move(list);
      shaders_ = library();
      rd::shadow_camera cam;
      cam.eye = {0, 0, 3};
      cam.orthographic_height = 2;
      cam.far_distance = 5;
      rd::shadow_settings settings{128, 2};
      auto& source = *camera.source();
      if (scene_case == 20)
        plan_ = rd::shadow_plan::spot(source, cam.eye, lamp, settings).value();
      else
        plan_ = rd::shadow_plan::directional(source, cam, {}, settings).value();
      UNLIT_CHECK(!shadows_.begin(device, *plan_, *shaders_).value());
      UNLIT_CHECK(!shadows_.begin(device, *plan_, *shaders_).value());
      return false;
    }
    auto lights = rd::forward_lighting::pack({0, 0, 100}, illumination(5).lights).value();
    caors::math::mat4_t<float> vp{1.f};
    UNLIT_CHECK(rd::opaque_request::begin_scene(device, list, format, lights, vp, library(), "mesh",
                                                "forward", 255)
                    .failed());
    if (scene_case == 25)
      opaque_ = rd::opaque_request::begin_environment_scene(device, list, format, lights, vp,
                                                            library(), *env_)
                    .value();
    else
      opaque_ =
          rd::opaque_request::begin_scene(device, list, format, lights, vp, library()).value();
    return true;
  }

public:
  bool advance(gpu::device& device) {
    if (picking_) {
      if (!picking_->advance(device))
        return false;
      picking_.reset();
    }
    if (round_ == 36)
      return canvas_.advance(device);
    if (round_ >= 28 && (!mapper_ || (round_ >= 33 && !fxaa_) || (round_ >= 34 && !srgb_))) {
      auto effect = !mapper_ ? rd::post_effect::tone_map
                    : !fxaa_ ? rd::post_effect::fxaa
                             : rd::post_effect::encode_srgb;
      if (!post_request_) {
        UNLIT_CHECK(
            rd::post_request::begin(device, library(), effect, gpu::texture_format::depth32_float)
                .failed());
        post_request_ = rd::post_request::begin(device, library(), effect, format).value();
      }
      auto ready = post_request_->try_take(device);
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      (!mapper_ ? mapper_ : !fxaa_ ? fxaa_ : srgb_) = std::move(*ready).value();
      UNLIT_CHECK(post_request_->try_take(device)->error() == rd::material_issue::stale);
      post_request_.reset();
    }
    if (round_ == 31 && !debug_ && !prepare_debug(device))
      return false;
    if (round_ == 30 && !result_)
      return transfer_hdr(device);
    auto target_format = round_ >= 29 ? gpu::texture_format::rgba16_float : format;
    if (result_) {
      auto bytes = result_->status();
      if (!bytes)
        return false;
      UNLIT_CHECK(bytes->ok());
      auto data = bytes->value().bytes.view();
      if (round_ == 29) {
        UNLIT_CHECK(data.size() == 32 * 16 * 8);
        std::uint16_t channels[4]{};
        std::memcpy(channels, data.data() + (32 * 12 + 8) * 8, 8);
        // 正入射红光为 4 × 0.8 × 0.97，蓝色自发光为 64/255。
        UNLIT_CHECK(channels[0] >= 0x4230 && channels[0] <= 0x423a);
        UNLIT_CHECK(channels[1] == 0 && channels[2] >= 0x3403 && channels[2] <= 0x3405 &&
                    channels[3] == 0x3c00);
        result_.reset();
        ++round_;
        return false;
      }
      if (round_ == 30) {
        UNLIT_CHECK(data.size() == 48);
        for (unsigned i = 0; i < 48; ++i)
          UNLIT_CHECK(data[i] == std::byte(i + (i >= 24 ? 8 : 0)));
        result_.reset();
        hdr_ = {};
        ++round_;
        return false;
      }
      UNLIT_CHECK(data.size() == 32 * 16 * 4);
      auto pixel = data.subspan((32 * 12 + 8) * 4, 4);
      if (round_ >= 26) {
        auto channel = [&](unsigned x, unsigned c) {
          return std::to_integer<int>(data[(32 * 8 + x) * 4 + c]);
        };
        if (round_ >= 31) {
          if (round_ == 35) {
            auto filmic = [](float value) {
              float x = value / 255.f / 1.2f;
              return 255.f * x * (x + .1f) / (x * (x + .6f) + .15f);
            };
            // 天空、阴影内仅有 IBL、无遮挡的直接光与 IBL。
            UNLIT_CHECK(std::abs(std::to_integer<int>(data[0]) - filmic(81)) < 3);
            UNLIT_CHECK(std::abs(channel(8, 0) - filmic(40)) < 3);
            UNLIT_CHECK(std::abs(channel(24, 0) - filmic(238)) < 3);
            UNLIT_CHECK(channel(8, 3) == 255 && channel(24, 3) == 255);
            result_.reset();
            surfaces_.clear();
            debug_.reset();
            mapper_.reset();
            fxaa_.reset();
            srgb_.reset();
            env_.reset();
            sky_.reset();
            ++round_;
            std::puts("forward-pixels-ok");
            return false;
          }
          bool brighter = round_ >= 32;
          if (round_ <= 32) {
            auto at = [&](unsigned x, unsigned y, unsigned c) {
              return std::to_integer<int>(data[(32 * y + x) * 4 + c]);
            };
            // 相同线段位于左侧半透明材质与右侧实体后方，两档曝光下颜色相同。
            UNLIT_CHECK(at(8, 9, 0) == 255 && std::abs(at(8, 9, 1) - 64) <= 1 &&
                        at(8, 9, 2) == 255);
            UNLIT_CHECK(at(24, 9, 0) == 0 && std::abs(at(24, 9, 2) - (brighter ? 96 : 52)) <= 1);
            UNLIT_CHECK(at(24, 7, 1) == 255 && at(24, 7, 2) == 0);
            UNLIT_CHECK(at(15, 14, 3) == 0 && at(16, 14, 3) == 255 &&
                        std::abs(at(16, 14, 0) - 124) <= 2);
            UNLIT_CHECK(at(16, 13, 3) == 0 && at(16, 15, 3) == 0);
          }
          if (round_ >= 33) {
            unsigned partial = 0;
            for (std::size_t i = 3; i < data.size(); i += 4) {
              auto a = std::to_integer<int>(data[i]);
              if (a > 0 && a < 191)
                ++partial;
              for (unsigned c = 1; c <= 3; ++c)
                UNLIT_CHECK(std::to_integer<int>(data[i - c]) <= a);
            }
            UNLIT_CHECK(partial > 0);
          }
          if (round_ == 34) {
            UNLIT_CHECK(std::abs(channel(8, 0) - 158) <= 2 && std::abs(channel(8, 1) - 135) <= 2);
            UNLIT_CHECK(std::abs(channel(24, 2) - 165) <= 2 && channel(8, 3) == 191);
          } else {
            UNLIT_CHECK(std::abs(channel(8, 0) - (brighter ? 125 : 88)) <= 1);
            UNLIT_CHECK(std::abs(channel(8, 1) - (brighter ? 88 : 51)) <= 1);
            UNLIT_CHECK(channel(8, 2) == 0 && channel(8, 3) == 191);
            UNLIT_CHECK(std::abs(channel(24, 2) - (brighter ? 96 : 52)) <= 1 &&
                        channel(24, 3) == 255);
          }
          for (unsigned c = 0; c < 4; ++c)
            UNLIT_CHECK(data[c] == std::byte{});
          result_.reset();
          ++round_;
          return false;
        }
        // 红在近端时应覆盖绿色；同深度按原序让绿色最后叠加。
        UNLIT_CHECK(std::abs(channel(8, 0) - (round_ == 28 ? 64 : 128)) <= 1);
        UNLIT_CHECK(std::abs(channel(8, 1) - (round_ == 28 ? 128 : 64)) <= 1);
        UNLIT_CHECK(std::abs(channel(8, 3) - 191) <= 1);
        UNLIT_CHECK(channel(24, 0) == 0 && channel(24, 1) == 0 && channel(24, 2) == 64 &&
                    channel(24, 3) == 255);
      } else if (round_ >= 22) {
        int bg = std::to_integer<int>(data[0]);
        UNLIT_CHECK(std::abs(bg - (round_ == 24 ? 162 : round_ == 23 ? 41 : 81)) <= 2);
        UNLIT_CHECK(data[3] == std::byte{255});
        if (round_ == 24)
          UNLIT_CHECK(data[1] == std::byte{0});
        int left = std::to_integer<int>(data[(32 * 8 + 8) * 4]);
        int right = std::to_integer<int>(data[(32 * 8 + 24) * 4]);
        // 标准材质遮蔽为 128/255。1 lux 的均匀环境贡献约 40，无遮挡时另有 198 直接光。
        if (round_ == 25)
          UNLIT_CHECK(std::abs(left - 238) <= 2);
        else if (round_ != 24)
          UNLIT_CHECK(std::abs(left - (round_ == 23 ? 20 : 40)) <= 2);
        if (round_ == 24)
          UNLIT_CHECK(left > 50 && right == 255);
        else
          UNLIT_CHECK(std::abs(right - (round_ == 23 ? 218 : 238)) <= 3);
        env_.reset();
        sky_.reset();
      } else if (round_ >= 16) {
        for (unsigned x : {8u, 24u}) {
          auto hit = data.subspan((32 * 8 + x) * 4, 4);
          int value = std::to_integer<int>(hit[0]);
          if (round_ >= 19 && x == 8) {
            if (round_ == 21)
              UNLIT_CHECK(value > 0 && value < 195);
            else
              UNLIT_CHECK(value == 0);
          } else if (round_ == 20)
            UNLIT_CHECK(value > 100);
          else
            UNLIT_CHECK(std::abs(value - 198) <= 1);
          UNLIT_CHECK(hit[1] == std::byte{0} && hit[2] == std::byte{64} &&
                      hit[3] == std::byte{255});
        }
        UNLIT_CHECK(data[(32 * 8 + 16) * 4 + 3] == std::byte{0});
      } else {
        // 默认红色，自定义重排为半强度绿色。两者都应叠加蓝色自发光。
        if (round_ >= 5) {
          auto expected = illumination(round_).expected;
          UNLIT_CHECK(std::abs(std::to_integer<int>(pixel[0]) - expected) <= 1);
          UNLIT_CHECK(pixel[1] == std::byte{0});
        } else {
          bool green = round_ == 1 || round_ == 4;
          UNLIT_CHECK(pixel[0] == std::byte(green ? 0 : 255));
          UNLIT_CHECK(pixel[1] == std::byte(green ? 128 : 0));
        }
        UNLIT_CHECK(pixel[2] == std::byte{64} && pixel[3] == std::byte{255});
      }
      if (round_ < 22)
        UNLIT_CHECK(data[3] == std::byte{0});
      result_.reset();
      if (round_ == 19) {
        UNLIT_CHECK(shadows_.begin(device, *plan_, *shaders_).value());
        if (!reuse_) {
          reuse_ = true;
          return false;
        }
        reuse_ = false;
        shadows_.invalidate();
        plan_.reset();
        shaders_.reset();
        receivers_ = {};
      }
      ++round_;
      return false;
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
      if (round_ < 31) {
        if constexpr (requires { pass.depth(); }) {
          if (round_ == 28)
            UNLIT_CHECK(rd::forward_recipe::compose(pass, *mapper_, {}).error() ==
                        rd::material_issue::incompatible);
        }
        if (feature_) {
          recipe.add(rd::requirement::required,
                     [shadow = *feature_](const auto&) { return shadow; });
          feature_.reset();
        }
        recipe.add(rd::requirement::required, [pass](const auto&) { return pass; });
      } else if constexpr (requires { pass.depth(); }) {
        rd::manual_exposure exposure{2, round_ == 31 || round_ == 35 ? 2.f : 3.f};
        UNLIT_CHECK(rd::forward_recipe::compose(pass, *mapper_, {1000, 0}).failed());
        UNLIT_CHECK(mapper_->apply(key).failed());
        rd::blackboard empty;
        rd::frame missing_frame{};
        auto post = mapper_->apply(key, exposure).value();
        UNLIT_CHECK(post.prepare({device, missing_frame, empty, {}}) ==
                    rd::readiness::missing_input);
        std::vector<rd::post_filter> filters;
        if (round_ == 33 || round_ == 34) {
          UNLIT_CHECK(rd::forward_recipe::compose(pass, *fxaa_, exposure).failed());
          UNLIT_CHECK(fxaa_->apply(key, exposure).failed());
          filters.push_back(*fxaa_);
        }
        if (round_ == 34) {
          rd::post_filter reversed[]{*srgb_, *fxaa_};
          UNLIT_CHECK(rd::forward_recipe::compose(pass, *mapper_, exposure, reversed).failed());
          rd::post_filter twice[]{*srgb_, *srgb_};
          UNLIT_CHECK(rd::forward_recipe::compose(pass, *mapper_, exposure, twice).failed());
          UNLIT_CHECK(srgb_->apply(key, exposure).failed());
          filters.push_back(*srgb_);
        }
        feature_.reset();
        auto forward = rd::forward_recipe::compose(pass, *mapper_, exposure, filters).value();
        recipe = std::move(forward.definition);
        key = forward.color;
        if (round_ <= 32) {
          auto debug = debug_->over(key, forward.depth);
          UNLIT_CHECK(debug.prepare({device, missing_frame, empty, {}}) ==
                      rd::readiness::missing_input);
          key = debug.color();
          recipe.add(rd::requirement::required, [debug](const auto&) { return debug; });
        }
      }
      recipe.add(rd::requirement::required, [key](const auto&) { return download{key}; });
      auto runtime = recipe.instantiate(device).value();
      rd::frame frame{1, 1, 1, 32, 16, gpu::texture_format::bgra8_unorm};
      UNLIT_CHECK(runtime.build(device, frame).error().reason == rd::readiness::unavailable);
      frame.format = target_format;
      auto built = runtime.build(device, frame).value();
      if (round_ == 34) {
        auto other = recipe.instantiate(device).value();
        auto smaller = frame;
        smaller.width /= 2;
        UNLIT_CHECK(other.build(device, smaller).ok());
        UNLIT_CHECK(runtime.build(device, frame).error().code == rd::pipeline_issue::invalid_frame);
      }
      auto count = round_ < 19 || round_ >= 25 || reuse_ ? 0u : round_ == 20 ? 1u : 2u;
      auto order = built.plan.order();
      if (round_ == 35) {
        count = 2;
        UNLIT_CHECK(order.size() == 5 && order[3] == "tone_map" && order[4] == "readback");
      } else if (round_ >= 31) {
        UNLIT_CHECK(order.size() == 3u + unsigned(round_ <= 32) + unsigned(fxaa_.has_value()) +
                                        unsigned(srgb_.has_value()) &&
                    order[0] == "opaque" && order[1] == "tone_map" && order.back() == "readback");
        if (round_ <= 32)
          UNLIT_CHECK(order[2].starts_with("debug.world."));
        if (fxaa_)
          UNLIT_CHECK(order[2] == "fxaa");
        if (srgb_)
          UNLIT_CHECK(order[3] == "encode_srgb");
      } else
        UNLIT_CHECK(order.size() == 2 + count);
      if ((round_ >= 19 && round_ < 25) || round_ == 35) {
        UNLIT_CHECK(order[count] == "opaque");
        for (unsigned i = 0; i < count; ++i)
          UNLIT_CHECK(order[i].starts_with("shadow."));
        unsigned reads = 0;
        for (auto& edge : built.plan.dependencies())
          if (edge.data && edge.before.starts_with("shadow.") && edge.after == "opaque")
            ++reads;
        UNLIT_CHECK(reads == count);
        if (round_ == 19)
          UNLIT_CHECK(shadows_.begin(device, *plan_, *shaders_).value() == reuse_);
      }
      execution_.emplace(std::move(built.plan));
      if (round_ >= 31)
        UNLIT_CHECK(execution_->begin(device, {}, 32 * 16 * (8 + 4 + 4) + 15).error() ==
                    rg::issue::budget_exceeded);
      UNLIT_CHECK(execution_->begin(device).ok());
    };
    if (round_ >= 5 && (round_ != 15 || surfaces_.size() == 3) &&
        (round_ < 26 || surfaces_.size() == 6)) {
      if (!opaque_) {
        if (round_ >= 16 && round_ != 29) {
          if (!prepare_mesh(device))
            return false;
        } else {
          auto test = illumination(round_);
          auto lights = rd::forward_lighting::pack({0, 0, 2}, test.lights).value();
          rd::opaque_item items[] = {{surfaces_[round_ == 15 ? 2 : 0], library(), "triangle"}};
          UNLIT_CHECK(rd::opaque_request::begin_lit(device, items, target_format, lights, library(),
                                                    "unlit")
                          .failed());
          opaque_ =
              rd::opaque_request::begin_lit(device, items, target_format, lights, library(), "lit")
                  .value();
        }
      }
      auto done = opaque_->try_take(device);
      if (!done)
        return false;
      UNLIT_CHECK(done->ok());
      if (sky_) {
        auto combined = done->value().with_sky(device, *sky_).value();
        execute(combined, combined.color());
      } else
        execute(done->value(), done->value().color());
      opaque_.reset();
      return false;
    }
    if (round_ >= 2 && round_ < 5) {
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
      UNLIT_CHECK(edited_
                      ->set(schema::emission_metallic,
                            rd::float4{0, 0, 64.f / 255.f, round_ == 15 ? 1.f : 0.f})
                      .ok());
      UNLIT_CHECK(
          edited_->set(schema::surface_factors, rd::float4{1, 128.f / 255.f, 1, 0.5f}).ok());
      if (round_ >= 26) {
        auto id = surfaces_.size();
        UNLIT_CHECK(
            edited_->set_alpha_mode(id == 5 ? rd::alpha_mode::mask : rd::alpha_mode::blend).ok());
        UNLIT_CHECK(
            edited_->set(schema::base_color, rd::float4{0, 0, 0, id == 5 ? .2f : .5f}).ok());
        UNLIT_CHECK(edited_
                        ->set(schema::emission_metallic,
                              rd::float4{id == 3 ? 1.f : 0.f, id == 4 ? 1.f : 0.f, 0, 0})
                        .ok());
      }
      pending_ = edited_->prepare(device).value();
    }
    auto ready = pending_->poll(device);
    UNLIT_CHECK(ready.ok());
    if (!ready.value())
      return false;
    UNLIT_CHECK(edited_->publish(device, std::move(*pending_)).ok());
    surfaces_.push_back(edited_->current(device).value());
    if (round_ < 2)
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
