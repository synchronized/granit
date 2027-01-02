// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../support/shaders/shaders.h"
#include "image_regression.h"
#include <caors/math/projection.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/rendering/geometry_upload.h>
#include <granit/standard/canvas/canvas.h>
#include <granit/standard/debug/debug_draw.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/forward/unlit.h>
#include <granit/standard/material/surface.h>
#include <granit/standard/picking/picking.h>
#include <granit/standard/post/post.h>
#include <granit/standard/text/text.h>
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

using granit_tests::library;
// 自定义特性只通过公开版本和视图检查阴影输入，实际绘制仍由下游接收端完成。
struct inspect_shadow {
  rd::shadow_maps maps;
  rd::readiness prepare(const rd::feature_input& ctx) const {
    return maps.outputs(ctx.inputs).empty() ? rd::readiness::missing_input : rd::readiness::ready;
  }
  bool build(const rd::feature_input& ctx, rd::blackboard& board, rg::builder& graph) const {
    auto versions = maps.outputs(board);
    auto pass = graph.add_pass("shadow.custom");
    if (pass.failed() || versions.empty() || maps.sample(versions.size()))
      return false;
    for (std::size_t i = 0; i < versions.size(); ++i) {
      auto sample = maps.sample(i);
      if (!sample || !ctx.device.contains(sample->view) || sample->resolution == 0 ||
          !(sample->near_distance < sample->far_distance) ||
          graph.read(pass.value(), versions[i]).failed())
        return false;
    }
    return true;
  }
};
struct lighting_case {
  std::vector<rd::light> lights;
  int expected;
};
inline lighting_case illumination(unsigned index) {
  constexpr float power = 0.8f * std::numbers::pi_v<float>;
  constexpr caors::vec3 red{1, 0, 0};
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
  std::optional<gpu::texture_view_request> base_pending_;
  gpu::texture_view view_, base_view_;
  gpu::sampler_request sampling_[8];
  gpu::sampler samplers_[8];
  std::optional<rd::canvas_request> request_;
  std::optional<rd::canvas_layer> empty_, layer_;
  std::optional<rg::execution> execution_;
  std::optional<gpu::readback> result_;
  std::optional<gpu::submission> frame_draw_;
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
          {8, 1, 1, 2, format, gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
      sampling_[0] = d.request_sampler();
      sampling_[1] = d.request_sampler({.mag_filter = gpu::filter_mode::linear, .max_lod = .25f});
      sampling_[2] = d.request_sampler({.min_filter = gpu::filter_mode::linear, .max_lod = .25f});
      sampling_[3] = d.request_sampler({.min_lod = 1});
      sampling_[4] = d.request_sampler({.mag_filter = gpu::filter_mode::linear});
      sampling_[5] = d.request_sampler({.min_filter = gpu::filter_mode::linear});
      sampling_[6] = d.request_sampler({.address_u = gpu::address_mode::repeat});
      sampling_[7] = d.request_sampler({.address_u = gpu::address_mode::mirror_repeat});
      return false;
    }
    if (!pending_) {
      auto ready = texture_->try_take();
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      image_ = std::move(*ready).value();
      pending_ = d.request_texture_view(image_.ref(), {0, 2, 0, 1});
      base_pending_ = d.request_texture_view(image_.ref(), {0, 1, 0, 1});
      auto batch = d.create_upload_batch().value();
      using pixel = std::array<unsigned char, 4>;
      std::array<pixel, 8> base;
      base.fill({0, 255, 0, 255});
      base.back() = {255, 0, 0, 255};
      std::array<pixel, 4> mip;
      mip.fill({0, 0, 255, 255});
      UNLIT_CHECK(
          batch.upload_texture(image_.ref(), {0, 0, 0, 0, 8, 1}, {}, std::as_bytes(std::span(base)))
              .ok());
      UNLIT_CHECK(
          batch.upload_texture(image_.ref(), {1, 0, 0, 0, 4, 1}, {}, std::as_bytes(std::span(mip)))
              .ok());
      auto cmd = std::move(batch).finish().value();
      UNLIT_CHECK(d.default_queue().submit(cmd).status == gpu::submit_status::accepted);
    }
    if (!empty_) {
      auto req = rd::canvas_request::begin(d, library(), format, viewport, {}).value();
      empty_ = req.try_take(d)->value();
      UNLIT_CHECK(req.try_take(d)->error() == rd::material_issue::stale);
    }
    if (!request_) {
      for (unsigned i = 0; i < std::size(samplers_); ++i) {
        if (!samplers_[i].empty())
          continue;
        auto sampler = sampling_[i].try_take();
        if (!sampler)
          return false;
        UNLIT_CHECK(sampler->ok());
        samplers_[i] = std::move(*sampler).value();
      }
      if (view_.empty()) {
        auto view = pending_->try_take();
        if (!view)
          return false;
        UNLIT_CHECK(view->ok());
        view_ = std::move(*view).value();
      }
      auto base = base_pending_->try_take();
      if (!base)
        return false;
      UNLIT_CHECK(base->ok());
      base_view_ = std::move(*base).value();
      rd::canvas_list list;
      UNLIT_CHECK(list.fill_rect({10, 20, 8, 16}, {1, 0, 0, 1}).ok());
      rd::canvas_state state{view_.ref(), samplers_[0].ref(),
                             rd::canvas_rect{12.2f, 22.2f, 3.2f, 4.f}};
      UNLIT_CHECK(list.fill_rect({10, 20, 16, 16}, {1, 1, 1, .5f}, state).ok());
      // 同一图像分别限制采样器和视图。裁剪放大行，保留左侧混合与右侧空白对照。
      auto draw = [&](unsigned row, unsigned index, bool magnify) {
        rd::canvas_rect rect{magnify ? 10.25f : 18.f, 20.f + row, magnify ? 12.f : 3.f, 1};
        rd::canvas_state sample{index < 4 ? view_.ref() : base_view_.ref(), samplers_[index].ref(),
                                rd::canvas_rect{18, 20, 3, 8}};
        UNLIT_CHECK(list.fill_rect(rect, {1, 1, 1, 1}, sample).ok());
      };
      draw(0, 0, false);
      draw(1, 3, true);
      draw(2, 1, false);
      draw(3, 2, false);
      draw(4, 4, false);
      draw(5, 5, false);
      draw(6, 1, true);
      draw(7, 2, true);
      // 两列像素中心的 U 为 17/16 和 31/16，分别区分钳制、重复与镜像重复。
      auto wrap = [&](float y, unsigned sampler) {
        rd::canvas_vertex vertices[] = {{{21, y}, {.625f, .5f}},
                                        {{23, y}, {2.375f, .5f}},
                                        {{23, y + 1}, {2.375f, .5f}},
                                        {{21, y + 1}, {.625f, .5f}}};
        constexpr std::uint32_t indices[]{0, 1, 2, 0, 2, 3};
        UNLIT_CHECK(
            list.append(vertices, indices, {base_view_.ref(), samplers_[sampler].ref()}).ok());
      };
      wrap(21, 0);
      wrap(22, 6);
      wrap(23, 7);
      UNLIT_CHECK(list.fill_rect({24, 20, 2, 16}, {0, 0, 1, 1}).ok());
      rd::debug_list debug{2};
      rd::debug_point a{{18, 30}, {1, 1, 0, 1}}, b{{24, 30}, {1, 1, 0, 1}},
          c{{18, 34}, {1, 1, 0, 1}};
      rd::screen_primitive shapes[] = {rd::screen_line{a, b, 2}, rd::screen_triangle{a, b, c}};
      UNLIT_CHECK(debug.append(shapes).ok());
      UNLIT_CHECK(debug.append_screen_to(list, rd::canvas_rect{18, 28, 4, 8}).ok());
      debug.clear();
      UNLIT_CHECK(rd::canvas_request::begin(d, library(), format, {}, list).failed());
      UNLIT_CHECK(
          rd::canvas_request::begin(d, library(), format, viewport, list, {.budget = 0}).error() ==
          rd::material_issue::allocation_failed);
      request_ = rd::canvas_request::begin(d, library(), format, viewport, list,
                                           {.uploads = gpu::upload_policy::queued})
                     .value();
      list.clear();
    }
    if (!layer_) {
      auto done = request_->try_take(d);
      if (!done)
        return false;
      UNLIT_CHECK(done->ok());
      layer_ = std::move(*done).value();
      view_.reset();
      base_view_.reset();
      for (auto& sampler : samplers_)
        sampler.reset();
      image_.reset();
    }
    unsigned size = round_ == 1 ? 20 : round_ == 2 ? 32 : 16;
    if (result_) {
      auto done = result_->status();
      if (!done)
        return false;
      UNLIT_CHECK(done->ok());
      UNLIT_CHECK(frame_draw_);
      auto complete = d.default_queue().reached(frame_draw_->point());
      UNLIT_CHECK(complete.ok());
      if (!complete.value())
        return false;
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
          check(10, 0, 0, 0, 255, 255);
          check(10, 1, 0, 0, 255, 255);
          // u=5/6 对应纹素坐标 6+1/6，线性缩小应混入 1/6 的红色。
          for (unsigned row : {2u, 4u}) {
            check(10, row, 0, 255, 0, 255);
            check(10, row + 1, 43, 213, 0, 255);
          }
          // 放大时纹素坐标为 6+1/3，两个采样器的过滤选择与缩小时相反。
          check(10, 6, 85, 170, 0, 255);
          check(10, 7, 0, 255, 0, 255);
          check(11, 1, 255, 0, 0, 255);
          check(12, 1, 255, 0, 0, 255);
          check(11, 2, 0, 255, 0, 255);
          check(12, 2, 255, 0, 0, 255);
          check(11, 3, 255, 0, 0, 255);
          check(12, 3, 0, 255, 0, 255);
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
      frame_draw_ = sent.observer;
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
    recipe.add_texture_readback("readback", key);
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
    rd::visibility view;
    UNLIT_CHECK(view.consume(world_.publish().value(), clip, {0, 0, 10}).ok());
    auto list = rd::draw_list::collect(d, view).value();
    rd::visibility shifted;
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
// 在同一组重叠物体上切换材质。保留已经完成的整个 Forward 通道，
// 直到新排序、绑定、深度写入和混合管线全部就绪。
struct alpha_transition {
  enum class frame { original, waiting_opaque, opaque, waiting_blend, blend };
  frame step = frame::original;
  std::optional<rd::material_instance> instance;
  std::vector<rd::object> objects;
  std::optional<rd::forward_opaque> active;
  std::optional<rd::prepared_material> preparing;
  std::optional<rd::opaque_request> candidate;

  void change(gpu::device& device, bool blend) {
    auto mode = blend ? rd::alpha_mode::blend : rd::alpha_mode::opaque;
    auto color = blend ? caors::vec4{1, 0, 0, 0} : caors::vec4{0, 0, 1, 0};
    UNLIT_CHECK(instance->set_alpha_mode(mode).ok());
    UNLIT_CHECK(instance->set(rd::standard_surface::emission_metallic, color).ok());
    preparing = instance->prepare(device).value();
    step = blend ? frame::waiting_blend : frame::waiting_opaque;
  }

  bool prepare(gpu::device& device) {
    if (preparing) {
      auto ready = preparing->poll(device);
      UNLIT_CHECK(ready.ok());
      if (!ready.value())
        return false;
      auto old = instance->current(device).value();
      UNLIT_CHECK(instance->publish(device, std::move(*preparing)).ok());
      preparing.reset();
      auto next = instance->current(device).value();
      UNLIT_CHECK(old.alpha() != next.alpha() && old.group() != next.group());
      // 同一个实例同时出现在左侧近层和右侧遮挡物之后。
      unsigned replaced = 0;
      for (auto& object : objects) {
        auto& binding = object.materials.front();
        if (binding.group() == old.group()) {
          binding = next;
          ++replaced;
        }
      }
      UNLIT_CHECK(replaced == 2);
      rd::scene scene(1);
      UNLIT_CHECK(scene.replace({1, 0}, objects).ok());
      rd::visibility view;
      caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                   {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
      UNLIT_CHECK(view.consume(scene.publish().value(), clip, {0, 0, 100}).ok());
      auto list = rd::draw_list::collect(device, view).value();
      UNLIT_CHECK(list.packets().size() == 4);
      auto lights = rd::forward_lighting::pack({0, 0, 3}, {}).value();
      auto begin = [&](const gpu::shader_library& shaders) {
        return rd::opaque_request::begin_scene(device, list, gpu::texture_format::rgba8_unorm,
                                               lights, caors::math::mat4_t<float>{1.f}, shaders);
      };
      auto shaders = library();
      if (step == frame::waiting_blend) {
        // 缺少混合入口时拒绝整批请求，保留当前不透明场景。
        auto format = gpu::target_shader_format();
        auto* mesh = shaders.find("mesh", format);
        auto* forward = shaders.find("forward", format);
        UNLIT_CHECK(mesh && forward);
        gpu::shader_artifact subset[] = {*mesh, *forward};
        auto incomplete = gpu::shader_library::load(subset).value();
        auto failed = begin(incomplete);
        UNLIT_CHECK(failed.failed() && failed.error() == rd::material_issue::incompatible);
      }
      candidate = begin(shaders).value();
      // 材质已发布，完整场景尚未交付。此时继续录制旧版本。
      UNLIT_CHECK(!candidate->try_take(device));
      return true;
    }
    auto done = candidate->try_take(device);
    if (!done)
      return false;
    UNLIT_CHECK(done->ok());
    active = std::move(*done).value();
    candidate.reset();
    step = step == frame::waiting_opaque ? frame::opaque : frame::blend;
    return true;
  }

  bool verify(gpu::device& device, std::span<const std::byte, regression::bytes> data) {
    bool solid = step == frame::opaque || step == frame::waiting_blend;
    // 不透明蓝色遮住后面的绿色。恢复混合后，近红远绿需重新从远到近合成。
    regression::baseline expected{26,
                                  "alpha transition",
                                  1,
                                  {},
                                  {0, 0, 64, 255},
                                  regression::solid(solid ? regression::rgba{0, 0, 255, 255}
                                                          : regression::rgba{128, 64, 0, 191})};
    auto error = regression::compare(expected, data);
    if (error)
      std::fprintf(stderr, "alpha transition %u (%u,%u) %c expected %d, got %d\n",
                   static_cast<unsigned>(step), error->x, error->y, "RGBA"[error->channel],
                   error->expected, error->actual);
    UNLIT_CHECK(!error);
    if (step == frame::opaque)
      change(device, true);
    return step == frame::blend;
  }
};

// 使用不同颜色的两个纹素，确认选中的 UV 真正进入了材质计算。
struct mapped_case {
  std::optional<rd::material> previous;
  std::optional<gpu::texture_request> request;
  gpu::texture image;
  gpu::texture_view_request viewing;
  gpu::sampler_request filtering;
  gpu::sampler sampler;
  std::optional<rd::material_instance> instance;
  std::optional<rd::prepared_material> candidate;
  std::optional<rd::material> surface, blended, neutral;
  gpu::texture white;
  gpu::texture_view white_view;
  bool advance(gpu::device& d, bool textured, bool partial, bool mask, bool back_lighting) {
    if (surface) {
      if (!mask || partial || neutral)
        return true;
      // 继续使用同一张基色贴图。模式变化不能污染已交付的遮罩快照。
      auto ready = instance->try_publish(d, *candidate);
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      if (blended) {
        neutral = std::move(*ready).value();
        return true;
      }
      blended = std::move(*ready).value();
      UNLIT_CHECK(surface->alpha() == rd::alpha_mode::mask &&
                  blended->alpha() == rd::alpha_mode::blend);
      // 清除基色贴图后补白色，之前的混合和遮罩快照仍须读到原图。
      using schema = rd::standard_surface;
      UNLIT_CHECK(instance->set_alpha_mode(rd::alpha_mode::opaque).ok());
      UNLIT_CHECK(schema::apply(d, *instance, {.emission = {0, 1, 0}}, {}).ok());
      UNLIT_CHECK(!instance->has_override(schema::base_color_map).value());
      candidate =
          schema::prepare(d, *instance, {.white = white_view.ref(), .sampler = sampler.ref()})
              .value();
      return false;
    }
    // 无切线的组合路径用白色补齐 MR 和自发光，保持原有回读基准。
    if ((partial || (mask && textured)) && white_view.empty()) {
      if (!request) {
        request = d.request_texture({1, 1, 1, 1, gpu::texture_format::rgba8_unorm,
                                     gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
        return false;
      }
      if (white.empty()) {
        auto ready = request->try_take();
        if (!ready)
          return false;
        UNLIT_CHECK(ready->ok());
        white = std::move(*ready).value();
        auto batch = d.create_upload_batch().value();
        constexpr unsigned char pixel[]{255, 255, 255, 255};
        UNLIT_CHECK(batch
                        .upload_texture(white.ref(), {0, 0, 0, 0, 1, 1}, {},
                                        std::as_bytes(std::span(pixel)))
                        .ok());
        auto commands = std::move(batch).finish().value();
        UNLIT_CHECK(d.default_queue().submit(commands).accepted());
        viewing = d.request_texture_view(white.ref());
      }
      auto view = viewing.try_take();
      if (!view)
        return false;
      UNLIT_CHECK(view->ok());
      white_view = std::move(*view).value();
      request.reset();
    }
    if (!request) {
      request = d.request_texture(
          {2, 1, 1, 1,
           textured ? gpu::texture_format::rgba8_unorm_srgb : gpu::texture_format::rgba8_unorm,
           gpu::texture_usage::sampled | gpu::texture_usage::copy_dst});
      if (sampler.empty())
        filtering = d.request_sampler();
      return false;
    }
    if (image.empty()) {
      auto ready = request->try_take();
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      image = std::move(*ready).value();
      viewing = d.request_texture_view(image.ref());
      auto batch = d.create_upload_batch().value();
      unsigned char pixels[] = {0, 0, 0, 255, 64, 128, 255, 255};
      if (textured) {
        // UV0 选择右侧纹素。首次发布为 sRGB 128，替换后为纯红。
        if (mask)
          pixels[3] = 0;
        if (mask && previous && !partial)
          pixels[7] = 128;
        pixels[4] = previous ? 255 : 128;
        pixels[5] = pixels[6] = 0;
      }
      UNLIT_CHECK(batch
                      .upload_texture(image.ref(), {0, 0, 0, 0, 2, 1}, {0, 8},
                                      std::as_bytes(std::span(pixels)))
                      .ok());
      auto commands = std::move(batch).finish().value();
      UNLIT_CHECK(d.default_queue().submit(commands).accepted());
    }
    if (sampler.empty()) {
      auto filter = filtering.try_take();
      if (!filter)
        return false;
      UNLIT_CHECK(filter->ok());
      sampler = std::move(*filter).value();
    }
    if (!candidate) {
      auto view = viewing.try_take();
      if (!view)
        return false;
      UNLIT_CHECK(view->ok());
      using schema = rd::standard_surface;
      if (!instance)
        instance.emplace(schema::create(portable::standard().find_program(
                                            "standard", partial    ? "textured_mesh_uv_ibl"
                                                        : textured ? "textured_mesh_textured_ibl"
                                                                   : "mapped_mesh_mapped_ibl"))
                             .value());
      rd::surface_map map{view->value().ref(), sampler.ref()};
      if (textured) {
        rd::surface_values values{.emission = {0, 0, 64.f / 255.f}, .occlusion = 128.f / 255.f};
        if (mask) {
          if (previous)
            UNLIT_CHECK(instance->set_sidedness(rd::surface_sidedness::single_sided).ok());
          // 左纹素透明。右纹素首次恰好等于阈值，替换后高于阈值。
          values.base_color.w = .5f;
          values.alpha_cutoff = previous ? .25f : .5f;
        }
        auto rev = instance->revision();
        if (!previous) {
          UNLIT_CHECK(instance->prepare(d).failed());
          // 仅基色模板无需平坦法线。临时输入不写回实例，放弃候选后仍须显式绑定。
          auto fallback =
              schema::prepare(d, *instance, {.white = map.view, .sampler = map.sampler});
          UNLIT_CHECK(fallback.ok());
          UNLIT_CHECK(!instance->has_override(schema::base_color_map).value());
        }
        UNLIT_CHECK(schema::apply(d, *instance, values, {.normal = map}).failed());
        UNLIT_CHECK(instance->revision() == rev);
        rd::surface_maps maps{.base_color = map};
        if (partial)
          maps.occlusion = rd::surface_map{white_view.ref(), sampler.ref()};
        rd::surface_uvs uv{};
        uv.normal.rotation = 1;
        UNLIT_CHECK(schema::apply(d, *instance, values, maps, uv).failed());
        UNLIT_CHECK(instance->revision() == rev);
        uv.normal = {};
        if (mask)
          uv.base_color = {
              .set = rd::surface_uv_set::uv1, .offset = {1, .25f}, .rotation = 1.57079633f};
        // 资源替换沿用已设坐标，省略坐标也应保留遮罩边界。
        if (previous) {
          UNLIT_CHECK(schema::apply(d, *instance, values, maps).ok());
        } else {
          rd::surface_options options{.uv = uv};
          if (mask) {
            options.alpha = rd::alpha_mode::mask;
            options.sidedness = rd::surface_sidedness::double_sided;
          }
          UNLIT_CHECK(schema::apply_full(d, *instance, values, maps, options).ok());
          UNLIT_CHECK(schema::apply_full(d, *instance, values, maps, options).ok());
        }
        UNLIT_CHECK(instance->revision() == rev + 1);
      } else {
        if (back_lighting)
          UNLIT_CHECK(instance->set_sidedness(rd::surface_sidedness::double_sided).ok());
        UNLIT_CHECK(
            schema::apply(d, *instance,
                          {.emission = {1, 1, 1}, .normal_scale = back_lighting ? 1.f : 0.f},
                          {map, map, map, map, map})
                .ok());
      }
      candidate = partial ? schema::prepare(d, *instance,
                                            {.white = white_view.ref(), .sampler = sampler.ref()})
                                .value()
                          : instance->prepare(d).value();
    }
    auto ready = instance->try_publish(d, *candidate);
    if (!ready)
      return false;
    UNLIT_CHECK(ready->ok());
    if (textured && !previous) {
      previous = std::move(*ready).value();
      image = {};
      request.reset();
      candidate.reset();
      return false;
    }
    surface = std::move(*ready).value();
    if (mask && !partial) {
      UNLIT_CHECK(instance->set_alpha_mode(rd::alpha_mode::blend).ok());
      UNLIT_CHECK(instance->set_sidedness(rd::surface_sidedness::double_sided).ok());
      candidate = instance->prepare(d).value();
      return false;
    }
    return true;
  }
};

class scenario {
  std::optional<mapped_case> mapped_;
  alpha_transition transition_;
  std::optional<pick_case> picking_;
  rd::scene mask_world_{1};
  std::vector<std::pair<rd::pick_request, rd::object_id>> mask_picks_;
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
          rd::world_line{a, b, 1}, rd::world_triangle{l, r, t, rd::debug_visibility::always},
          rd::world_line{{{-1, -.8125f, -1}, {1, 0, 0, 1}}, {{1, -.8125f, 1}, {0, 0, 1, 1}}, 1}};
      UNLIT_CHECK(list.append(primitives).ok());
      caors::math::mat4_t<float> vp{1.f};
      UNLIT_CHECK(
          rd::debug_request::begin(d, library(), list, vp, {32, 16}, format, {.budget = 479})
              .error() == rd::material_issue::allocation_failed);
      pending_debug_ =
          rd::debug_request::begin(d, library(), list, vp, {32, 16}, format,
                                   {.budget = 480, .uploads = gpu::upload_policy::queued})
              .value();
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
  std::size_t verified_images_{};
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
    auto sent = queue.submit(read);
    frame_draw_ = sent.observer;
    result_ = sent.download;
    UNLIT_CHECK(result_);
    return false;
  }
  std::vector<rd::material> surfaces_;
  std::optional<rd::material> paired_;
  std::optional<rd::opaque_request> opaque_;
  std::optional<rd::material_instance> edited_;
  std::optional<rd::prepared_material> pending_;
  std::optional<rd::unlit_request> preparing_;
  std::optional<rg::execution> execution_;
  std::optional<gpu::readback> result_;
  static constexpr auto format = gpu::texture_format::rgba8_unorm;
  std::optional<rd::geometry_upload_request> mesh_request_;
  rd::shadow_cache shadows_;
  rd::forward_view_state comparison_;
  std::optional<rd::forward_view_state> window_, encoded_;
  enum class capture { none, direct, hdr } capture_{};
  std::vector<std::byte> direct_bytes_;
  std::optional<rd::post_filter> window_filter_;
  std::optional<rg::execution> terminal_;
  std::vector<std::byte> reference_;

  std::optional<rd::shadow_maps> feature_;
  bool reuse_{};
  std::optional<rd::shadow_maps> pinned_shadow_;
  gpu::texture_view_ref first_shadow_view_{};
  std::uint64_t first_shadow_id_{};
  // 保留静态基线，额外绘制同一几何的新姿态和跨帧旧快照。
  enum class pose_frame { fixed, moved, previous };
  pose_frame pose_frame_{};
  rd::scene skin_world_{2};
  std::optional<rd::snapshot> previous_;
  std::optional<rd::palette_batch_request> palette_;
  std::optional<gpu::submission> pose_upload_, frame_draw_;
  rd::joint_palette rest_, moved_, single_;
  std::vector<std::pair<rd::pick_request, std::optional<rd::object_id>>> skin_picks_;
  bool prepare_poses(gpu::device& device) {
    if (rest_.size())
      return true;
    if (!palette_) {
      using matrix = caors::math::mat4_t<float>;
      matrix rest[]{matrix{1.f}, matrix{1.f}};
      matrix moved[]{matrix{1.f}, matrix{1.f}};
      // 同一帧对的 1/4 与 1/2 分别复现静止和位移参考姿态。跨过 16 位偏移边界。
      rest[1][3][0] = 1;
      rest[1][3][2] = -.5f;
      moved[1][3][0] = -3;
      moved[1][3][2] = 1.5f;
      std::vector<matrix> padding(256, matrix{1.f});
      std::vector<rd::palette_matrices> poses(256, rd::palette_matrices{padding});
      poses.insert(poses.begin(), rest);
      poses.emplace_back(moved);
      palette_.emplace(rd::palette_batch_request::begin(device, poses).value());
    }
    auto ready = palette_->try_take_queued(device);
    if (!ready)
      return false;
    UNLIT_CHECK(ready->ok() && ready->value().value.size() == 258);
    pose_upload_ = ready->value().upload;
    const auto& poses = ready->value().value;
    const auto& first = poses.front();
    const auto& last = poses.back();
    single_ = poses[1];
    rest_ = first.interpolate(last, .25f).value();
    moved_ = first.interpolate(last, .5f).value();
    UNLIT_CHECK(rest_.layout() == moved_.layout() && rest_.group() == moved_.group());
    UNLIT_CHECK(rest_ != moved_ && rest_.first_joint() == 0 && moved_.target_joint() == 65538);
    palette_.reset();
    return true;
  }
  bool mask_pass_{};
  bool skin_mask_{}, vat_{};
  std::optional<rd::mesh_animation_request> animated_;
  // 两端点插值后与关节基线相同。第三帧是单帧实例的静止位置。
  static constexpr unsigned last_frame = 21846;
  void bake_vertices(gpu::device& device, const rd::geometry& source, unsigned frames) {
    constexpr float xy[][2] = {{-.28f, -.35f}, {.28f, -.35f}, {0, .35f}};
    std::vector<rd::animated_vertex> data(frames * 3);
    for (unsigned f = 0; f < frames; ++f) {
      float x = f == 0 ? .5f : f == frames - 1 ? -1.5f : 0.f;
      for (unsigned i = 0; i < 3; ++i)
        data[3 * f + i] = {{xy[i][0] + x, xy[i][1], -.5f * x}, {0, 0, 1}, {1, 0, 0, 1}};
    }
    if (round_ == 25) {
      // 两端反向旋转，插值后还原基线切线空间。中心图元还会经过镜像与非均匀缩放。
      for (unsigned i = 0; i < 3; ++i) {
        auto& first = data[i];
        auto& last = data[6 + i];
        first.position = last.position = data[3 + i].position;
        first.normal = {-.6f, 0, .8f};
        last.normal = {.6f, 0, .8f};
        first.tangent = {.8f, 0, .6f, 1};
        last.tangent = {.8f, 0, -.6f, 1};
      }
    }
    rd::primitive parts[] = {{source, source.indices() ? 1u : 0u, 3, 0}};
    auto mesh = rd::mesh::create(device, parts, 1).value();
    animated_.emplace(rd::vertex_animation_request::begin(device, mesh, frames, data).value());
  }
  bool back_lighting_{};
  std::optional<rd::shadow_plan> plan_;
  std::optional<gpu::shader_library> shaders_;
  rd::draw_list receivers_;
  std::optional<rd::environment_request> upload_env_;
  std::optional<rd::environment_light> env_;
  std::optional<rd::opaque_request> sky_request_;
  std::optional<rd::forward_opaque> sky_;
  // 手工路径独立构造 32×16 的正交投影，对照通用视图的完整像素结果。
  static auto comparison_matrix() {
    namespace m = caors::math;
    // 水平移轴一个像素，直接指定非对称边界。
    return m::orthographic_rh_zo(-1.0625f, .9375f, -.5f, .5f, 1.6f, 5.f) *
           m::look_at_rh(caors::vec3{0, 0, 3}, caors::vec3{}, caors::vec3{0, 1, 0});
  }
  bool prepare_mesh(gpu::device& device) {
    // 用同一遮挡场景对照线性 LDR 和完整 HDR 管线的结果。
    const auto scene_case = round_ >= 35 ? 22u : round_;
    const auto scene_format = round_ >= 31 ? gpu::texture_format::rgba16_float : format;
    if (scene_case >= 22 && scene_case < 26 && !env_) {
      if (!upload_env_) {
        // 半强度和法线贴图用最小两级图集，保留4×4的接缝与角点对照。
        const unsigned edge = scene_case == 23 || scene_case == 25 ? 2u : 4u;
        std::vector<caors::vec3> pixels(6 * edge * edge, {0.5f, 0.5f, 0.5f});
        if (scene_case == 23) {
          // 蓝色左右各半，跨 RGBE 指数。面中心解码后插值仍为半强度灰色。
          for (std::size_t i = 0; i < pixels.size(); ++i)
            pixels[i][2] = float(i % 2);
        }
        if (scene_case == 24) {
          std::fill_n(pixels.begin(), 16, caors::vec3{0, 1, 1});
          std::fill_n(pixels.begin() + 16, 16, caors::vec3{1, 0, 0});
        }
        if (round_ == 36)
          pixels.front()[0] += 0.01f;
        auto baked = rd::environment_asset::bake(edge, pixels, 64).value();
        upload_env_.emplace(device, rd::environment_asset::load(baked.bytes()).value(),
                            rd::environment_request::options{.cube_ibl = round_ == 36});
      }
      auto ready = upload_env_->try_take(device);
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      env_ = rd::environment_light{ready->value(), 1, scene_case == 23 ? 0.5f : 1.f,
                                   scene_case == 24 ? std::numbers::pi_v<float> / 2 : 0};
      upload_env_.reset();
      caors::math::mat4_t<float> inv{1.f};
      if (scene_case == 24) {
        // 第 16 列射线在上下边缘分别命中两面交界和三面角点。
        caors::math::mat4_t<float> rays{1.f};
        rays[0][1] = .5f;
        rays[1][1] = 8.f / 15;
        rays[2][3] = -1;
        rays[3][0] = 31.f / 32;
        rays[3][1] = 31.f / 64;
        UNLIT_CHECK(caors::math::try_inverse(rays, inv));
      }
      if (round_ == 36)
        UNLIT_CHECK(caors::math::try_inverse(comparison_matrix(), inv));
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
      UNLIT_CHECK(shadows_.begin(device, *plan_, *shaders_, {.uploads = gpu::upload_policy::queued})
                      .value() == reuse_);
      if (round_ == 19 && !reuse_) {
        // 固定、移动、回看三次绘制。第三次可重写第一张贴图，但必须发布新视图。
        auto view = maps->value().sample(0)->view;
        gpu::resource_info info[2]{};
        UNLIT_CHECK(device.inspect(view, info).value().written == 2);
        UNLIT_CHECK(info[1].kind == gpu::request_stage::texture);
        if (vat_) {
          // 保留回看的蒙皮阴影，接下来的两个 VAT 姿态都不能覆盖它。
          UNLIT_CHECK(device.contains(pinned_shadow_->sample(0)->view));
          UNLIT_CHECK(info[1].id != first_shadow_id_);
        } else if (pose_frame_ == pose_frame::fixed) {
          first_shadow_view_ = view;
          first_shadow_id_ = info[1].id;
        } else if (pose_frame_ == pose_frame::moved) {
          UNLIT_CHECK(info[1].id != first_shadow_id_);
        } else {
          UNLIT_CHECK(!device.contains(first_shadow_view_));
          UNLIT_CHECK(info[1].id == first_shadow_id_);
          pinned_shadow_ = maps->value();
        }
      }
      feature_ = maps->value();
      auto light = rd::forward_lighting::pack({0, 0, 3}, sources).value();
      caors::math::mat4_t<float> vp{1.f};
      if (round_ == 36)
        vp = comparison_matrix();
      UNLIT_CHECK(rd::opaque_request::begin_shadowed_scene(device, receivers_, scene_format, light,
                                                           vp, *shaders_, maps->value(), 1)
                      .failed());
      if (env_)
        opaque_ = rd::opaque_request::begin_environment_scene(
                      device, receivers_, scene_format, light, vp, *shaders_, *env_,
                      {.shadows = &maps->value(), .uploads = gpu::upload_policy::queued})
                      .value();
      else
        opaque_ = rd::opaque_request::begin_shadowed_scene(device, receivers_, scene_format, light,
                                                           vp, *shaders_, maps->value(), 0,
                                                           {.uploads = gpu::upload_policy::queued})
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
    const bool textured = scene_case == 18 || scene_case == 22;
    if (scene_case == 25 || textured) {
      if (!mapped_)
        mapped_.emplace();
      if (!mapped_->advance(device, textured, scene_case == 22, mask_pass_, back_lighting_))
        return false;
    }
    bool skin = scene_case == 19 && pose_frame_ != pose_frame::fixed;
    if (!vat_ && (skin || skin_mask_) && !prepare_poses(device))
      return false;
    if (!mesh_request_ && !previous_ && !animated_) {
      // 两条流及索引都在本轮退出时释放，下一轮才创建实际几何。
      const float positions[] = {-0.28f, -0.35f, 0, 0.28f, -0.35f, 0, 0, 0.35f, 0};
      const float normals[] = {0, 0, 1, 0, 0, 1, 0, 0, 1};
      float uv_tangent[] = {.75f, .5f, 1, 0, 0, 1, .75f, .5f, 1, 0, 0, 1, .75f, .5f, 1, 0, 0, 1};
      if (mask_pass_ && textured) {
        // UV0 恒定，UV1 的 x 也恒定。只有旋转、平移 UV1 后才能恢复原来的左右分界。
        for (unsigned i : {0u, 6u, 12u}) {
          uv_tangent[i + 1] = .9f;
          uv_tangent[i + 2] = .25f;
          uv_tangent[i + 3] = i == 0 ? 1.f : i == 6 ? 0.f : .5f;
        }
      }
      rd::vertex_data streams[] = {{std::as_bytes(std::span(positions)), 12},
                                   {std::as_bytes(std::span(normals)), 12},
                                   {std::as_bytes(std::span(uv_tangent)), 24}};
      rd::vertex_attribute fields[] = {{0, 0, 0, rd::vertex_format::float3},
                                       {1, 1, 0, rd::vertex_format::float3},
                                       {2, 2, 0, rd::vertex_format::float2},
                                       {3, 2, 8, rd::vertex_format::float4}};
      if (mask_pass_ && textured)
        fields[3] = {4, 2, 8, rd::vertex_format::float2};
      const std::uint16_t short_indices[] = {0, 2, 0, 1};
      const std::uint32_t long_indices[] = {0, 1, 2, 0};
      std::optional<rd::index_data> indices;
      if (scene_case == 17 || (vat_ && skin_mask_))
        indices = rd::index_data{std::as_bytes(std::span(short_indices)), rd::index_format::uint16};
      else if (scene_case >= 18 && !(vat_ && scene_case == 25))
        indices = rd::index_data{std::as_bytes(std::span(long_indices)), rd::index_format::uint32};
      rd::skin_vertex influences[3];
      for (auto& v : influences)
        v = {{0, 1, 0, 1}, {.125f, .25f, .375f, .25f}};
      auto request = rd::geometry_upload_request::begin(
          device, {3, std::span(streams).first(mapped_ || skin ? 3u : 2u),
                   std::span(fields).first(skin       ? 4u
                                           : textured ? (mask_pass_ ? 4u : 3u)
                                           : mapped_  ? 4u
                                                      : 2u),
                   indices,
                   (skin || skin_mask_) ? std::span<const rd::skin_vertex>{influences}
                                        : std::span<const rd::skin_vertex>{}});
      UNLIT_CHECK(request.ok());
      mesh_request_.emplace(std::move(request).value());
      return false;
    }
    rd::geometry geo;
    std::optional<rd::mesh> baked;
    if (previous_) {
      geo = previous_->objects()[0].value.levels[0].resident->primitives()[0].source;
    } else if (animated_) {
      auto ready = animated_->try_take_queued(device);
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      pose_upload_ = ready->value().upload;
      baked = std::move(ready->value().value);
      geo = baked->primitives().front().source;
      animated_.reset();
      UNLIT_CHECK(geo.animation_frames() == (skin ? last_frame + 1 : 3) && !geo.required_joints());
    } else {
      auto ready = mesh_request_->try_take(device);
      if (!ready)
        return false;
      UNLIT_CHECK(ready->ok());
      geo = std::move(*ready).value();
      mesh_request_.reset();
      if (skin) {
        // 模拟按图元去掉切线，保留原始缓冲和上传校验过的关节流。
        auto fields = geo.attributes();
        UNLIT_CHECK(fields.size() == 6);
        geo = geo.select_attributes(
                     device, std::array{fields[0], fields[1], fields[2], fields[4], fields[5]})
                  .value();
        UNLIT_CHECK(geo.required_joints() == 2);
      }
      if (vat_) {
        bake_vertices(device, geo, skin ? last_frame + 1 : 3);
        return false;
      }
    }
    auto* indices = geo.indices();
    rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                    {8, 0, 12, rd::vertex_format::float3}};
    UNLIT_CHECK(rd::check_forward_layout(geo) == rd::forward_layout_issue::none);
    UNLIT_CHECK(rd::check_forward_layout(
                    gpu::vertex_layout{std::array{gpu::vertex_stream_layout{24}}, attrs}) ==
                rd::forward_layout_issue::reserved_location);
    rd::primitive parts[] = {{geo, indices ? 1u : 0u, 3, 0}};
    auto mesh = baked
                    ? *baked
                    : (indices ? rd::mesh::create(device, parts, 1) : rd::mesh::create(device, geo))
                          .value();
    std::vector<rd::object> objects(2);
    for (unsigned i = 0; i < 2; ++i) {
      auto& obj = objects[i];
      obj.world[3][0] = i ? 0.5f : -0.5f;
      obj.world[3][2] = 0.5f;
      obj.bounds = caors::math::sphere{{obj.world[3][0], 0, 0.5f}, 0.5f};
      obj.materials.push_back(surfaces_.front());
      obj.levels = {{0, mesh}};
      if (vat_ && scene_case == 25)
        obj.animation = rd::vertex_sample{2, 0, .5f};
      if (skin_mask_) {
        if (vat_)
          obj.animation = rd::vertex_sample{0, 2, .25f};
        else
          obj.pose = rest_;
      }
    }
    if (textured) {
      UNLIT_CHECK(rd::check_forward_layout(geo, rd::forward_inputs::textured) ==
                  rd::forward_layout_issue::none);
      UNLIT_CHECK(rd::check_forward_layout(geo, rd::forward_inputs::mapped) ==
                  rd::forward_layout_issue::missing_tangent);
      // 第 18 轮同时绘制替换前后的快照，阴影与 IBL 组合时左侧保留纯色材质。
      if (mask_pass_ && scene_case == 18) {
        auto behind = objects.front();
        // 复用位置和法线流，确保孔洞后方的纯色物体实际没有 UV 属性。
        auto plain = rd::geometry::create(device, geo.vertex_count(), geo.streams().first(2),
                                          geo.attributes().first(2))
                         .value();
        behind.levels = {{0, rd::mesh::create(device, plain).value()}};
        behind.world[3][2] = .8f;
        behind.bounds = caors::math::sphere{{-.5f, 0, .8f}, .5f};
        objects.front().materials[0] = *mapped_->previous;
        objects.back().materials[0] = *mapped_->surface;
        // 左侧沿 Z 镜像成为背面，双面材质应恢复直接光。右侧单面材质还有两个实例，
        // X 镜像仍面向相机，Z 镜像位于左侧最前方但必须被剔除。
        objects.front().world[2][2] = -1;
        auto mirrored = objects.back();
        mirrored.world[0][0] = -1;
        mirrored.world[3][0] = 0;
        mirrored.world[3][1] = .65f;
        mirrored.bounds = caors::math::sphere{{0, .65f, .5f}, .5f};
        auto back = objects.back();
        back.world[2][2] = -1;
        back.world[3][0] = -.5f;
        back.world[3][2] = .2f;
        back.bounds = caors::math::sphere{{-.5f, 0, .2f}, .5f};
        objects.push_back(mirrored);
        objects.push_back(back);
        objects.push_back(behind);
        // 下排两份透明实例共用一次绘制。左侧覆盖遮罩，右侧覆盖透明背景。
        for (float x : {-.5f, .5f}) {
          auto glass = objects.front();
          glass.materials[0] = *mapped_->blended;
          glass.world[3] = {x, -.65f, .25f, 1};
          glass.bounds = caors::math::sphere{{x, -.65f, .25f}, .5f};
          objects.push_back(glass);
        }
        auto leaf = objects.front();
        leaf.world[3][1] = -.65f;
        leaf.bounds = caors::math::sphere{{-.5f, -.65f, .5f}, .5f};
        objects.push_back(leaf);
        auto neutral = objects[1];
        neutral.materials[0] = *mapped_->neutral;
        neutral.world[3][1] = .65f;
        neutral.bounds = caors::math::sphere{{.5f, .65f, .5f}, .5f};
        objects.push_back(neutral);
      } else {
        if (scene_case == 18)
          objects.front().materials[0] = *mapped_->previous;
        objects.back().materials[0] = *mapped_->surface;
      }
      mapped_.reset();
    } else if (mapped_) {
      auto center = objects.front();
      center.world[3][0] = 0;
      center.world[0][0] = .8f;
      center.world[2][2] = -2;
      center.bounds = caors::math::sphere{{0, 0, .5f}, .4f};
      center.materials[0] = *mapped_->surface;
      objects.push_back(center);
      mapped_.reset();
    }
    if (round_ == 36) {
      // 同一几何与变换，后绘制的纯色材质不能覆盖先绘制的贴图材质。
      auto duplicate = objects.back();
      duplicate.materials[0] = surfaces_[2];
      objects.push_back(duplicate);
    }
    if (scene_case >= 19 && scene_case < 25) {
      auto blocker = objects.front();
      if (mask_pass_)
        blocker.materials[0] = objects.back().materials[0];
      blocker.world[3][2] = 2;
      if (scene_case == 21)
        blocker.world[3][0] = -0.60f;
      blocker.bounds = caors::math::sphere{{blocker.world[3][0], 0, 2}, 0.5f};
      objects.push_back(blocker);
      if (mask_pass_) {
        // 右侧接收面上方另有一个朝向光源反面的单面投影物，应保持受光。
        blocker.world[2][2] = -1;
        blocker.world[3][0] = .5f;
        blocker.bounds = caors::math::sphere{{.5f, 0, 2}, .5f};
        objects.push_back(blocker);
      }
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
      if (scene_case == 27) {
        std::swap(stack[0], stack[1]);
        // 保持屏幕轮廓，反转世界 Z。裁剪 Z 随世界 Z 递增，但除以 W 后顺序相反。
        for (auto& item : stack) {
          float z = 1.f - item.world[3][2], w = .5f + z;
          item.world[0][0] = item.world[1][1] = w;
          item.world[3][0] *= w;
          item.world[3][2] = z;
          item.bounds = caors::math::sphere{{item.world[3][0], 0, z}, .5f * w};
        }
      }
      objects = std::move(stack);
    }
    if (skin) {
      UNLIT_CHECK(rd::snapshot::create(objects).failed());
      for (auto& obj : objects) {
        if (vat_)
          obj.animation = rd::vertex_sample{0, last_frame, .25f};
        else
          obj.pose = rest_;
      }
      // 两个接收面只更新左侧实例。投影物同样必须由顶点着色器移到左侧。
      objects[0].world[3][0] = objects[2].world[3][0] = 0;
      objects[0].world[3][2] = .25f;
      objects[2].world[3][2] = 1.75f;
      if (vat_) {
        objects[1].animation = rd::vertex_sample{1, 1, 0};
        objects[2].animation = rd::vertex_sample{0, last_frame, .5f};
      } else {
        objects[1].pose = single_;
        objects[2].pose = moved_;
      }
      objects[0].bounds = caors::math::sphere{{-.25f, 0, .375f}, .75f};
    }
    auto source = rd::snapshot::create(objects);
    UNLIT_CHECK(source.ok());
    rd::visibility camera;
    caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                 {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
    if (skin) {
      if (pose_frame_ == pose_frame::moved) {
        auto ids = skin_world_.replace({vat_ ? 2u : 1u, 0}, objects).value();
        previous_ = skin_world_.publish().value();
        if (vat_)
          objects[0].animation = objects[2].animation;
        else
          objects[0].pose = moved_;
        rd::change change{rd::operation::update, ids[0], objects[0]};
        UNLIT_CHECK(skin_world_.apply({vat_ ? 2u : 1u, 1}, {&change, 1}).ok());
        source = skin_world_.publish();
      } else
        source = *previous_;
    }
    if (mask_pass_ && scene_case == 18) {
      auto ids = mask_world_.replace({vat_ ? 3u : skin_mask_ ? 2u : 1u, 0}, objects).value();
      rd::visibility view;
      UNLIT_CHECK(view.consume(mask_world_.publish().value(), clip, {0, 0, 100}).ok());
      auto picking = rd::draw_list::collect(device, view).value();
      // 独立阶段测试库只含实心拾取程序，禁止静默填平孔洞。
      auto missing = rd::pick_request::begin(device, library(), picking,
                                             caors::math::mat4_t<float>{1.f}, {32, 16}, {7, 8});
      UNLIT_CHECK(missing.failed() && missing.error() == rd::pick_issue::incompatible);
      const rd::pick_point points[] = {{7, 8}, {8, 8}, {15, 2}, {24, 8}, {8, 13}};
      const unsigned expected[] = {4, 0, 2, 1, 7};
      for (unsigned i = 0; i < std::size(points); ++i) {
        auto request =
            rd::pick_request::begin(device, portable::standard(), picking,
                                    caors::math::mat4_t<float>{1.f}, {32, 16}, points[i]);
        UNLIT_CHECK(request.ok());
        mask_picks_.emplace_back(std::move(request).value(), ids[expected[i]]);
      }
    }
    if (scene_case == 26) {
      transition_.objects = objects;
      picking_.emplace().start(device, objects, clip);
    }
    UNLIT_CHECK(camera.consume(source.value(), clip, {0, 0, 100}).ok());
    auto list = rd::draw_list::collect(device, camera).value();
    if (skin) {
      auto rows = source.value().objects();
      // 单姿态和插值实例在排序后仍须合批，并保留各自的采样参数与拾取身份。
      std::optional<std::uint64_t> order[]{1, 0};
      UNLIT_CHECK(list.sort(order).ok());
      UNLIT_CHECK(list.packets()[1].id == rows[0].id);
      if (vat_) {
        UNLIT_CHECK(list.packets()[0].animation && list.packets()[0].animation->first == 1);
        UNLIT_CHECK(list.batches(UINT32_MAX).value().size() == 1);
      } else {
        UNLIT_CHECK(list.packets()[0].pose == single_);
      }
      auto pick = [&](unsigned x, std::optional<rd::object_id> id, float near_plane = 0) {
        caors::math::mat4_t<float> projection{1.f};
        projection[3][2] = -near_plane;
        auto request =
            rd::pick_request::begin(device, portable::standard(), list, projection, {32, 16},
                                    {x, 8}, {.uploads = gpu::upload_policy::queued});
        UNLIT_CHECK(request.ok());
        skin_picks_.emplace_back(std::move(request).value(), id);
      };
      bool moved = pose_frame_ == pose_frame::moved;
      pick(moved ? 8 : 16, rows[0].id);
      pick(moved ? 16 : 8, std::nullopt);
      pick(24, rows[1].id);
      // 两侧夹逼裁剪深度，旧版本为 0.25，新版本为 0.5。
      float z = moved ? .5f : .25f;
      pick(moved ? 8 : 16, rows[0].id, z - .001f);
      pick(moved ? 8 : 16, std::nullopt, z + .001f);
    }
    if (scene_case >= 26) {
      UNLIT_CHECK(list.packets().size() == 4);
      auto dark = rd::forward_lighting::pack({0, 0, 3}, {}).value();
      caors::math::mat4_t<float> projection{1.f};
      if (scene_case == 27) {
        projection[2][2] = .2f;
        projection[3][2] = .25f;
        projection[2][3] = 1;
        projection[3][3] = .5f;
      }
      opaque_ = rd::opaque_request::begin_scene(device, list, scene_format, dark, projection,
                                                library(), {.uploads = gpu::upload_policy::queued})
                    .value();
      return true;
    }
    UNLIT_CHECK(list.batches(2).value().size() == (round_ == 36                     ? 3u
                                                   : mask_pass_ && scene_case == 18 ? 7u
                                                   : scene_case == 25 || textured   ? 2u
                                                                                    : 1u));
    if (scene_case >= 19 && scene_case < 25) {
      UNLIT_CHECK(list.packets().size() == (round_ == 36 ? 3 : 2));
      receivers_ = std::move(list);
      shaders_ = textured || skin ? portable::standard() : library();
      rd::shadow_camera cam;
      cam.eye = {0, 0, 3};
      cam.orthographic_height = 2.f;
      cam.far_distance = 5;
      rd::shadow_settings settings{128, 2};
      if (round_ == 36) {
        // 与手工组合路径共用场景。让输入和协调器先析构，独立推进迁移后的视图。
        auto renderer =
            rd::forward_renderer::create(device, *shaders_, *mapper_, *env_,
                                         {.opaque_depth_step = 4.f, .depth_prepass = true})
                .value();
        // 近裁剪面排除遮挡物，但完整快照仍须让它投射阴影。
        cam.near_distance = 1.6f;
        cam.orthographic_height = 1.f;
        cam.aspect = 2.125f;
        rd::view observed;
        rd::forward_input input{
            observed, std::get<rd::directional_light>(sources[0]), settings, {2, 2}};
        rd::forward_view_state first, second;
        UNLIT_CHECK(renderer.begin(device, first, input).error() ==
                    rd::material_issue::invalid_parameter);
        rd::camera lens{.eye = cam.eye,
                        .near_distance = 1.6f,
                        .far_distance = 5,
                        .orthographic_height = 1.f,
                        .horizontal_shift = .0625f};
        UNLIT_CHECK(observed.consume(*camera.source(), lens, {32, 16}).ok());
        UNLIT_CHECK(observed.objects().visible().size() == 3);
        UNLIT_CHECK(renderer.begin(device, first, input).ok());
        UNLIT_CHECK(renderer.begin(device, first, input).error() == rd::material_issue::not_ready);
        input.uploads = gpu::upload_policy::queued;
        UNLIT_CHECK(renderer.begin(device, second, input).ok());
        UNLIT_CHECK(renderer.begin(device, encoded_.emplace(), input).ok());
        input.window = window_filter_ ? *window_filter_ : *srgb_;
        UNLIT_CHECK(renderer.begin(device, window_.emplace(), input).ok());
        // 后续观察不能覆盖已启动的投影，第二个状态仍须匹配手工路径。
        lens.horizontal_shift = 0;
        UNLIT_CHECK(observed.consume(*camera.source(), lens, {16, 16}).ok());
        first.invalidate();
        UNLIT_CHECK(first.try_take(device)->error() == rd::material_issue::stale);
        comparison_ = std::move(second);
        UNLIT_CHECK(second.try_take(device)->error() == rd::material_issue::stale);
      }
      auto& source = *camera.source();
      if (scene_case == 20)
        plan_ = rd::shadow_plan::spot(source, cam.eye, lamp, settings).value();
      else
        plan_ = rd::shadow_plan::directional(source, cam, {}, settings).value();
      UNLIT_CHECK(
          !shadows_.begin(device, *plan_, *shaders_, {.uploads = gpu::upload_policy::queued})
               .value());
      if (mask_pass_) {
        auto missing = shadows_.begin(device, *plan_, library());
        UNLIT_CHECK(missing.failed() && missing.error() == rd::material_issue::incompatible);
      }
      UNLIT_CHECK(
          !shadows_.begin(device, *plan_, *shaders_, {.uploads = gpu::upload_policy::queued})
               .value());
      return false;
    }
    auto lights = rd::forward_lighting::pack({0, 0, 100}, illumination(5).lights).value();
    caors::math::mat4_t<float> vp{1.f};
    auto programs = textured ? portable::standard() : library();
    UNLIT_CHECK(rd::opaque_request::begin_scene(device, list, format, lights, vp, programs,
                                                {.instance_budget = 255})
                    .failed());
    if (scene_case == 25)
      opaque_ = rd::opaque_request::begin_environment_scene(device, list, format, lights, vp,
                                                            portable::standard(), *env_)
                    .value();
    else {
      if (textured)
        UNLIT_CHECK(
            rd::opaque_request::begin_scene(device, list, format, lights, vp, library()).failed());
      if (mask_pass_ && !skin_mask_) {
        // 仅贴图材质需要混合。缺少贴图混合入口必须失败，缺少纯色混合入口应可绘制。
        gpu::shader_artifact subset[] = {portable::artifact("mesh"), portable::artifact("forward"),
                                         portable::artifact("textured_mesh"),
                                         portable::artifact("textured_forward"),
                                         portable::artifact("textured_forward_blend")};
        auto missing = gpu::shader_library::load(std::span(subset).first(4)).value();
        auto rejected = rd::opaque_request::begin_scene(device, list, format, lights, vp, missing);
        UNLIT_CHECK(rejected.failed() && rejected.error() == rd::material_issue::incompatible);
        programs = gpu::shader_library::load(subset).value();
      }
      auto request = rd::opaque_request::begin_scene(device, list, format, lights, vp, programs,
                                                     {.uploads = gpu::upload_policy::queued});
      UNLIT_CHECK(request.ok());
      opaque_ = std::move(request).value();
    }
    return true;
  }

public:
  bool advance(gpu::device& device, gpu::swapchain* chain = nullptr) {
    while (!skin_picks_.empty()) {
      auto& [job, expected] = skin_picks_.back();
      auto hit = job.try_take(device, skin_world_);
      if (!hit)
        return false;
      UNLIT_CHECK(hit->ok() && hit->value() == expected);
      skin_picks_.pop_back();
    }
    while (!mask_picks_.empty()) {
      auto& [request, id] = mask_picks_.back();
      auto hit = request.try_take(device, mask_world_);
      if (!hit)
        return false;
      UNLIT_CHECK(hit->ok() && hit->value() == id);
      mask_picks_.pop_back();
    }
    if (picking_) {
      if (!picking_->advance(device))
        return false;
      picking_.reset();
    }
    if (round_ == 37)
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
    if (round_ == 36 && chain && !window_filter_) {
      auto config = chain->configuration().value();
      if (!post_request_)
        post_request_ = rd::post_request::begin(device, portable::standard(),
                                                rd::post_effect::encode_srgb, config.color.format)
                            .value();
      auto ready = post_request_->try_take(device);
      if (!ready)
        return false;
      window_filter_ = std::move(*ready).value();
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
      {
        UNLIT_CHECK(frame_draw_);
        auto complete = device.default_queue().reached(frame_draw_->point());
        UNLIT_CHECK(complete.ok());
        if (!complete.value())
          return false;
      }
      if (capture_ != capture::none) {
        UNLIT_CHECK(data.size() == 32 * 16 * 4);
        if (capture_ == capture::direct) {
          direct_bytes_.assign(data.begin(), data.end());
        } else {
          UNLIT_CHECK(direct_bytes_.size() == data.size());
          int peak = 0, total = 0, changed = 0;
          for (std::size_t i = 0; i < data.size(); i += 4) {
            UNLIT_CHECK(data[i + 3] == direct_bytes_[i + 3]);
            int pixel = 0;
            for (auto c : {0u, 1u, 2u}) {
              int delta = std::abs(std::to_integer<int>(data[i + c]) -
                                   std::to_integer<int>(direct_bytes_[i + c]));
              pixel = std::max(pixel, delta);
              total += delta;
            }
            peak = std::max(peak, pixel);
            changed += pixel != 0;
          }
          double mean = total / (32. * 16 * 3);
          std::printf("forward-direct-pixels changed=%d/512 peak=%d mean=%.5f\n", changed, peak,
                      mean);
          UNLIT_CHECK(peak <= 2 && mean <= .5);
          direct_bytes_.clear();
        }
        result_.reset();
        frame_draw_.reset();
        capture_ = capture::none;
        return false;
      }
      if (pose_upload_) {
        auto uploaded = pose_upload_->status();
        UNLIT_CHECK(uploaded && uploaded->ok());
        pose_upload_.reset();
        std::puts(vat_ ? "queued-vertex-animation-ok" : "queued-palette-ok");
      }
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
      UNLIT_CHECK(data.size() == regression::bytes);
      if (round_ == 26 && transition_.step != alpha_transition::frame::original) {
        bool finished = transition_.verify(device, data.first<regression::bytes>());
        result_.reset();
        if (finished) {
          transition_ = {};
          std::puts("alpha-transition-ok");
          ++round_;
        }
        return false;
      }
      if (round_ == 19 && pose_frame_ == pose_frame::previous) {
        auto channel = [&](unsigned x, unsigned c) {
          return std::to_integer<int>(data[(32 * 8 + x) * 4 + c]);
        };
        UNLIT_CHECK(channel(8, 3) == 0 && channel(16, 0) > 100 && channel(24, 0) > 100);
        result_.reset();
        previous_.reset();
        if (vat_) {
          pinned_shadow_.reset();
          shadows_.invalidate();
        }
        plan_.reset();
        shaders_.reset();
        receivers_ = {};
        if (!vat_) {
          std::puts("gpu-skinning-ok");
          vat_ = true;
          pose_frame_ = pose_frame::moved;
          return false;
        }
        vat_ = false;
        std::puts("gpu-vertex-animation-ok");
        ++round_;
        return false;
      }
      for (std::size_t i = 0; i < std::size(regression::baselines); ++i) {
        const auto& reference = regression::baselines[i];
        if (mask_pass_ || round_ != reference.round)
          continue;
        // 阴影缓存复用会重复同一轮。重复帧仍须通过，但不能顶替遗漏的场景。
        UNLIT_CHECK(i <= verified_images_);
        auto error = regression::compare(reference, data.first<regression::bytes>());
        if (error)
          std::fprintf(stderr, "%s (%u,%u) %c expected %d +/- %d, got %d\n", reference.name,
                       error->x, error->y, "RGBA"[error->channel], error->expected,
                       error->tolerance, error->actual);
        UNLIT_CHECK(!error);
        if (i == verified_images_)
          ++verified_images_;
      }
      auto pixel = data.subspan((32 * 12 + 8) * 4, 4);
      if (round_ >= 26) {
        auto channel = [&](unsigned x, unsigned c) {
          return std::to_integer<int>(data[(32 * 8 + x) * 4 + c]);
        };
        if (round_ >= 31) {
          if (round_ >= 35) {
            auto filmic = [](float value) {
              float x = value / 255.f / 1.2f;
              return 255.f * x * (x + .1f) / (x * (x + .6f) + .15f);
            };
            // 天空、阴影内仅有 IBL、无遮挡的直接光与 IBL。
            UNLIT_CHECK(std::abs(std::to_integer<int>(data[0]) - filmic(81)) < 3);
            UNLIT_CHECK(std::abs(channel(8, 0) - filmic(40)) < 3);
            if (round_ == 36)
              std::fprintf(stderr, "coplanar prepass=%d red=%d\n", int(!reference_.empty()),
                           channel(24, 0));
            UNLIT_CHECK(std::abs(channel(24, 0) - filmic(238)) < 3);
            UNLIT_CHECK(channel(8, 3) == 255 && channel(24, 3) == 255);
            result_.reset();
            // 第 35 轮保留原有固定图像基线，第 36 轮使用真实投影逐字节对照两条路径。
            if (round_ == 35) {
              env_.reset();
              sky_.reset();
              ++round_;
              return false;
            }
            if (reference_.empty()) {
              reference_.assign(data.begin(), data.end());
              return false;
            }
            UNLIT_CHECK(std::ranges::equal(reference_, data));
            reference_.clear();
            comparison_.invalidate();
            std::puts("forward-view-state-ok");
            surfaces_.clear();
            debug_.reset();
            mapper_.reset();
            fxaa_.reset();
            srgb_.reset();
            window_filter_.reset();
            env_.reset();
            sky_.reset();
            ++round_;
            UNLIT_CHECK(verified_images_ == std::size(regression::baselines));
            std::puts("image-regression-ok");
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
        if (round_ == 27)
          UNLIT_CHECK(!regression::compare(regression::blend, data.first<regression::bytes>()));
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
        if (round_ == 23)
          UNLIT_CHECK(std::abs(std::to_integer<int>(data[2]) - 41) <= 2);
        if (round_ == 24) {
          UNLIT_CHECK(data[1] == std::byte{0});
          // 红面与灰面插值。交界为 3/4 红，角点为 2/3 红，两个后端均检查。
          int a = std::to_integer<int>(data[16 * 4]);
          int b = std::to_integer<int>(data[(15 * 32 + 16) * 4]);
          UNLIT_CHECK(std::abs(std::max(a, b) - 122) <= 2);
          UNLIT_CHECK(std::abs(std::min(a, b) - 108) <= 2);
        }
        int left = std::to_integer<int>(data[(32 * 8 + 8) * 4]);
        int right = std::to_integer<int>(data[(32 * 8 + 24) * 4]);
        // 标准材质遮蔽为 128/255。1 lux 的均匀环境贡献约 40，无遮挡时另有 198 直接光。
        if (mask_pass_) {
          // 左侧接收面透过遮罩孔洞受光，右侧接收面本身的孔洞露出天空。
          UNLIT_CHECK(std::to_integer<int>(data[(32 * 8 + 6) * 4]) > 180);
          UNLIT_CHECK(data[(32 * 8 + 23) * 4] == data[0]);
          std::puts("sampled-mask-ok");
        }
        if (round_ == 25) {
          UNLIT_CHECK(std::abs(left - 238) <= 2);
          auto center = data.subspan((32 * 8 + 16) * 4, 4);
          if (back_lighting_) {
            // 翻转扰动后的法线才能同时获得红色直接光与绿色环境光。
            UNLIT_CHECK(std::to_integer<int>(center[0]) > 90 &&
                        std::to_integer<int>(center[1]) > 128 && center[2] == std::byte{255});
            std::puts("mapped-back-lighting-ok");
          } else {
            // 默认模式保留原有背向法线，仅输出第二个纹素的自发光。
            UNLIT_CHECK(center[0] == std::byte{64} && center[1] == std::byte{128} &&
                        center[2] == std::byte{255});
          }
        } else if (round_ != 24)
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
          if (round_ == 18 && x == 8) {
            if (mask_pass_) {
              UNLIT_CHECK(std::abs(std::to_integer<int>(data[(32 * 8 + 7) * 4]) - 198) <= 2);
              UNLIT_CHECK(data[(32 * 8 + 23) * 4 + 3] == std::byte{0});
              UNLIT_CHECK(std::abs(std::to_integer<int>(data[(32 * 2 + 15) * 4]) - 198) <= 2);
              std::puts("surface-sidedness-ok");
              // 纹素 Alpha 128/255 × 因子 0.5。左侧红色约 44×0.75 + 198×0.25。
              auto lower = [&](unsigned col, unsigned c) {
                return std::to_integer<int>(data[(32 * 13 + col) * 4 + c]);
              };
              UNLIT_CHECK(std::abs(lower(8, 0) - 83) <= 2 && lower(8, 3) == 255);
              UNLIT_CHECK(std::abs(lower(24, 0) - 50) <= 2 && lower(24, 2) == 16 &&
                          lower(24, 3) == 64 && lower(23, 3) == 0);
              std::puts("textured-blend-ok");
              auto green = data.subspan((32 * 2 + 24) * 4, 4);
              // 红色直射光检查白色默认纹理，绿色自发光标识本次发布。
              UNLIT_CHECK(std::abs(std::to_integer<int>(green[0]) - 198) <= 2 &&
                          green[1] == std::byte{255} && green[3] == std::byte{255});
              std::puts("mixed-surface-default-ok");
              std::puts("transformed-uv1-ok");
            }
            // 128 sRGB 转线性后约 0.216，加上粗糙表面的镜面项。
            UNLIT_CHECK(std::abs(value - 44) <= 2);
          } else if (round_ >= 19 && x == 8) {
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
      if (round_ == 26) {
        transition_.change(device, false);
        return false;
      }
      if (round_ == 19) {
        UNLIT_CHECK(
            shadows_.begin(device, *plan_, *shaders_, {.uploads = gpu::upload_policy::queued})
                .value());
        if (!reuse_) {
          reuse_ = true;
          return false;
        }
        reuse_ = false;
        // 从新姿态回看旧版本时，同一绑定内只有姿态版本变化，缓存必须自行识别。
        plan_.reset();
        shaders_.reset();
        receivers_ = {};
        pose_frame_ = pose_frame_ == pose_frame::fixed ? pose_frame::moved : pose_frame::previous;
        return false;
      }
      // 保留原有全图基线，另绘制一次遮罩场景，独立核对孔洞和覆盖区。
      if (!mask_pass_ && (round_ == 18 || round_ == 22)) {
        mask_pass_ = true;
        return false;
      }
      // 复用遮罩孔洞和拾取基线。两个非静止关键帧插值得到单位变换。
      if (mask_pass_ && !skin_mask_) {
        skin_mask_ = true;
        return false;
      }
      if (skin_mask_ && !vat_) {
        rest_ = {};
        vat_ = true;
        return false;
      }
      if (round_ == 25 && back_lighting_) {
        if (!vat_) {
          vat_ = true;
          return false;
        }
        std::puts("vertex-animation-mapped-ok");
      }
      vat_ = false;
      skin_mask_ = false;
      mask_pass_ = false;
      if (round_ == 25 && !back_lighting_) {
        back_lighting_ = true;
        return false;
      }
      back_lighting_ = false;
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
      frame_draw_ = receipt.observer;
      result_ = receipt.download;
      execution_.reset();
      return false;
    }
    if (!reference_.empty()) {
      auto capture_image = [&](rd::pipeline_definition definition, capture mode) {
        auto runtime = definition.instantiate(device).value();
        auto built = runtime.build(device, {1, 1, 1, 32, 16, target_format}).value();
        execution_.emplace(std::move(built.plan));
        capture_ = mode;
        return execution_->begin(device).ok();
      };
      if (window_) {
        auto result = window_->try_take(device);
        if (!result)
          return false;
        UNLIT_CHECK(result->ok());
        auto& output = result->value();
        auto paths = output.paths();
        UNLIT_CHECK(paths.depth_prepass == rd::forward_path::enabled);
        UNLIT_CHECK(paths.depth_sort == rd::forward_path::already_ordered);
        UNLIT_CHECK((paths.direct_surface == rd::forward_path::enabled) == output.direct_surface());
        if (output.direct_surface()) {
          UNLIT_CHECK(paths.depth_shadows == rd::forward_path::enabled);
          if (device.binding_limits().max_bindings_per_group >= 13)
            UNLIT_CHECK(paths.cube_ibl == rd::forward_path::enabled);
        }
        auto runtime = output.definition.instantiate(device).value();
        auto size = chain ? chain->configuration().value().pixels : gpu::pixel_extent{32, 16};
        auto built =
            runtime.build(device, {1, 1, 1, size.width, size.height, target_format}).value();
        terminal_.emplace(std::move(built.plan));
        UNLIT_CHECK(terminal_->begin(device).ok());
        if (output.direct_surface()) {
          UNLIT_CHECK(capture_image(output.direct_readback().value(), capture::direct));
          std::puts("forward-direct-ok");
        } else {
          encoded_.reset();
        }
        window_.reset();
      }
      if (terminal_) {
        auto ready = terminal_->poll(device);
        UNLIT_CHECK(ready.ok());
        if (!ready.value())
          return false;
        if (chain) {
          auto got = chain->try_acquire();
          if (got.failed()) {
            UNLIT_CHECK(got.error().issue == gpu::acquire_issue::not_ready);
            return false;
          }
          auto image = std::move(got).value();
          auto sent = terminal_->submit(device, image);
          UNLIT_CHECK(sent.ok() && sent->accepted() && sent->observer);
          UNLIT_CHECK(chain->present(image, sent->observer->point()).error.ok());
          std::puts("forward-window-present-ok");
        }
        terminal_.reset();
      }
      if (encoded_) {
        auto prepared = encoded_->try_take(device);
        if (!prepared)
          return false;
        UNLIT_CHECK(prepared->ok());
        auto recipe = std::move(*prepared).value();
        auto post = (window_filter_ ? *window_filter_ : *srgb_).apply(recipe.color).value();
        recipe.definition.add(rd::requirement::required,
                              [post](const gpu::device&) { return post; });
        recipe.definition.add_texture_readback("hdr.readback", post.color());
        UNLIT_CHECK(capture_image(std::move(recipe.definition), capture::hdr));
        encoded_.reset();
        return false;
      }
      auto prepared = comparison_.try_take(device);
      if (!prepared)
        return false;
      UNLIT_CHECK(prepared->ok());
      UNLIT_CHECK(comparison_.try_take(device)->error() == rd::material_issue::stale);
      auto recipe = std::move(*prepared).value();
      recipe.definition.add_texture_readback("readback", recipe.color);
      auto runtime = recipe.definition.instantiate(device).value();
      auto built = runtime.build(device, {1, 1, 1, 32, 16, target_format}).value();
      execution_.emplace(std::move(built.plan));
      UNLIT_CHECK(execution_->begin(device).ok());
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
          rd::blackboard absent;
          UNLIT_CHECK(feature_->outputs(absent).empty());
          recipe.add(rd::requirement::required,
                     [shadow = *feature_](const auto&) { return inspect_shadow{shadow}; });
          feature_.reset();
        }
        // 第 1 轮允许略过不兼容的 Unlit，但回读仍要求它的颜色输出。
        recipe.add(round_ == 1 ? rd::requirement::optional : rd::requirement::required,
                   [pass](const auto&) { return pass; });
      } else if constexpr (requires { pass.depth(); }) {
        rd::manual_exposure exposure{2, round_ == 31 || round_ >= 35 ? 2.f : 3.f};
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
      if (round_ == 0) {
        // 注入尚未就绪的可选绘制，主视图仍须执行 Unlit 和像素回读。
        struct pending_draw {
          rd::readiness prepare(const rd::feature_input&) const { return rd::readiness::pending; }
          bool build(const rd::feature_input&, rd::blackboard&, rg::builder&) const {
            UNLIT_CHECK(false);
            return false;
          }
        };
        recipe.add(rd::requirement::optional, [](const auto&) { return pending_draw{}; });
      }
      recipe.add_texture_readback("readback", key);
      auto runtime = recipe.instantiate(device).value();
      rd::frame frame{1, 1, 1, 32, 16, gpu::texture_format::bgra8_unorm};
      auto denied = runtime.build(device, frame);
      UNLIT_CHECK(denied.failed() && denied.error().code == rd::pipeline_issue::required_feature);
      if (round_ == 1) {
        UNLIT_CHECK(denied.error().index == 1 &&
                    denied.error().reason == rd::readiness::missing_input);
      } else {
        UNLIT_CHECK(denied.error().reason == rd::readiness::unavailable);
      }
      // 修正格式后可用原序号重试，随后必须实际执行并回读。
      frame.format = target_format;
      auto built = runtime.build(device, frame).value();
      if (round_ == 0) {
        UNLIT_CHECK(built.skipped.size() == 1 && built.skipped.front().index == 1 &&
                    built.skipped.front().reason == rd::readiness::pending);
      } else if (round_ == 1) {
        UNLIT_CHECK(built.skipped.empty());
      }
      if (round_ == 34) {
        auto other = recipe.instantiate(device).value();
        auto smaller = frame;
        smaller.width /= 2;
        UNLIT_CHECK(other.build(device, smaller).ok());
        UNLIT_CHECK(runtime.build(device, frame).error().code == rd::pipeline_issue::invalid_frame);
      }
      auto count = round_ < 19 || round_ >= 25 || reuse_ ? 0u : round_ == 20 ? 1u : 2u;
      auto order = built.plan.order();
      if (round_ >= 35) {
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
      if ((round_ >= 19 && round_ < 25) || round_ >= 35) {
        UNLIT_CHECK(order[count] == "opaque");
        for (unsigned i = 0; i < count; ++i)
          UNLIT_CHECK(order[i].starts_with("shadow."));
        unsigned reads = 0;
        for (auto& edge : built.plan.dependencies())
          if (edge.data && edge.before.starts_with("shadow.") && edge.after == "opaque")
            ++reads;
        UNLIT_CHECK(reads == count);
        if (round_ == 19)
          UNLIT_CHECK(
              shadows_.begin(device, *plan_, *shaders_, {.uploads = gpu::upload_policy::queued})
                  .value() == reuse_);
      }
      execution_.emplace(std::move(built.plan));
      if (round_ >= 31)
        UNLIT_CHECK(execution_->begin(device, {}, 32 * 16 * (8 + 4 + 4) + 15).error() ==
                    rg::issue::budget_exceeded);
      UNLIT_CHECK(execution_->begin(device).ok());
    };
    if (round_ == 26 && transition_.active) {
      if (transition_.prepare(device))
        execute(*transition_.active, transition_.active->color());
      return false;
    }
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
      if (round_ == 26)
        transition_.active = done->value();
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
        if (round_ == 4) {
          UNLIT_CHECK(paired_);
          items[0] = {.surface = *paired_};
          paired_.reset();
        }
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
      // 同一片元既与 distant 独立组合，也通过归档中的完整程序绘制近处三角形。
      if (round_ == 1 && surfaces_.size() == 2) {
        auto archive = portable::load_fixtures();
        auto program = archive.find_program({"test", "custom", gpu::target_shader_format()});
        UNLIT_CHECK(program);
        auto& fragment = *program->fragment;
        auto cooked = rd::standard_surface_layout::resolve(fragment.code.format(),
                                                           fragment.reflection.entries().front());
        UNLIT_CHECK(cooked.ok());
        auto definition = schema::create(std::move(program)).value();
        UNLIT_CHECK(cooked.value().compare(definition.layout()).bytes);
        edited_.emplace(std::move(definition));
      } else {
        edited_.emplace(schema::create(library(), round_ ? "custom" : "unlit").value());
      }
      UNLIT_CHECK(schema::apply(*edited_, {.base_color = {1, 0, 0, 1},
                                           .emission = {0, 0, 64.f / 255.f},
                                           .metallic = round_ == 15 ? 1.f : 0.f,
                                           .occlusion = 128.f / 255.f})
                      .ok());
      if (round_ >= 26) {
        auto id = surfaces_.size();
        UNLIT_CHECK(
            edited_->set_alpha_mode(id == 5 ? rd::alpha_mode::mask : rd::alpha_mode::blend).ok());
        UNLIT_CHECK(
            edited_->set(schema::base_color, caors::vec4{0, 0, 0, id == 5 ? .2f : .5f}).ok());
        UNLIT_CHECK(edited_
                        ->set(schema::emission_metallic,
                              caors::vec4{id == 3 ? 1.f : 0.f, id == 4 ? 1.f : 0.f, 0, 0})
                        .ok());
      }
      pending_ = edited_->prepare(device).value();
    }
    auto ready = pending_->poll(device);
    UNLIT_CHECK(ready.ok());
    if (!ready.value())
      return false;
    UNLIT_CHECK(edited_->publish(device, std::move(*pending_)).ok());
    auto published = edited_->current(device).value();
    if (round_ == 1 && surfaces_.size() == 2) {
      paired_ = published;
      UNLIT_CHECK(rd::unlit_request::begin(device, published, library(), "triangle", "main", format)
                      .failed());
      rd::opaque_item mixed[] = {{published, library(), "triangle"}};
      UNLIT_CHECK(rd::opaque_request::begin(device, mixed, format).failed());
      preparing_ = rd::unlit_request::begin(device, published, format).value();
    } else {
      surfaces_.push_back(published);
      if (round_ == 26 && surfaces_.size() == 4)
        transition_.instance = std::move(*edited_);
      if (round_ == 0) {
        UNLIT_CHECK(rd::unlit_request::begin(device, published, format).failed());
        preparing_ =
            rd::unlit_request::begin(device, published, library(), "triangle", "main", format)
                .value();
      }
    }
    pending_.reset();
    edited_.reset();
    return false;
  }
};
#undef UNLIT_CHECK
} // namespace unlit_test
