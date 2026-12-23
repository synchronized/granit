// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../support/shaders/shaders.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/rendering/draw.h>
#include <granit/rendering/material.h>
#include <granit/standard/material/surface.h>

namespace material_test {
namespace rd = granit::rendering;
namespace gpu = granit::gpu;
#define MATERIAL_CHECK(expr)                                                                       \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "material failed at %d: %s\n", __LINE__, #expr);                        \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

inline constexpr auto tint_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90001");
inline constexpr auto image_id = rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90002");
inline constexpr auto sampler_id =
    rd::parameter_id::literal("741bd2b8-4929-43bb-ab8e-1a13cea90003");

inline rd::material_template surface(bool moved = false) {
  rd::parameter_desc fields[] = {{tint_id, "颜色", "tint", caors::vec4{1, 0, 0, 1}}};
  rd::resource_parameter_desc resources[] = {
      {image_id, "图像", gpu::binding_kind::texture, {1}},
      {sampler_id, "采样器", gpu::binding_kind::sampler, {2}}};
  if (moved) {
    resources[0].bindings = {3, 4};
    resources[1].bindings = {5};
  }
  return rd::material_template::create(
             portable::program(moved ? "sample_moved" : "sample"),
             {.family = "surface", .binding = 0, .parameters = fields, .resources = resources})
      .value();
}
// 使用第二台设备的 1 MiB 硬上限。按库实际计费增量检查，不把它解释为驱动显存。
class replacement {
  enum class phase { start, original, narrow, denied, reduced, retired, released, done };
  phase step = phase::start;
  gpu::texture_request request;
  gpu::texture_view_request viewing;
  gpu::texture_view narrow;
  gpu::texture reduced;
  std::uint64_t baseline{}, original{}, peak{}, remaining{};

public:
  bool advance(gpu::device& peer) {
    // 两份相同的表示即使按紧密排列也超过预算，单份已在本设备成功分配。
    gpu::texture_desc full{320, 320, 1, 3, {}, gpu::texture_usage::sampled};
    auto backing = [&] { return peer.memory_usage().value().resources.backing; };
    switch (step) {
    case phase::start:
      baseline = backing();
      request = peer.request_texture(full);
      step = phase::original;
      break;
    case phase::original: {
      auto ready = request.try_take();
      if (!ready)
        return false;
      MATERIAL_CHECK(ready->ok());
      original = backing();
      MATERIAL_CHECK(original > baseline);
      viewing = peer.request_texture_view(ready->value().ref(), {1, 1});
      step = phase::narrow;
      break;
    }
    case phase::narrow: {
      auto ready = viewing.try_take();
      if (!ready)
        return false;
      MATERIAL_CHECK(ready->ok());
      narrow = std::move(*ready).value();
      MATERIAL_CHECK(backing() == original);
      request = peer.request_texture(full);
      step = phase::denied;
      break;
    }
    case phase::denied: {
      auto denied = request.try_take();
      if (!denied)
        return false;
      MATERIAL_CHECK(denied->failed() && denied->error().issue == gpu::request_issue::budget_limit);
      MATERIAL_CHECK(denied->error().required > denied->error().available);
      MATERIAL_CHECK(backing() == original && peer.contains(narrow.ref()));
      request = peer.request_texture({128, 128, 1, 1, {}, full.usage});
      step = phase::reduced;
      break;
    }
    case phase::reduced: {
      auto ready = request.try_take();
      if (!ready)
        return false;
      MATERIAL_CHECK(ready->ok());
      reduced = std::move(*ready).value();
      peak = backing();
      MATERIAL_CHECK(peak > original && peak <= peer.effective_budget().value().resources.value());
      remaining = peak - (original - baseline);
      narrow.reset();
      step = phase::retired;
      break;
    }
    case phase::retired:
      if (backing() != remaining)
        return false;
      MATERIAL_CHECK(peer.contains(reduced.ref()));
      std::printf("streaming-budget-ok %llu + %llu = %llu bytes over baseline\n",
                  static_cast<unsigned long long>(original - baseline),
                  static_cast<unsigned long long>(remaining - baseline),
                  static_cast<unsigned long long>(peak - baseline));
      reduced.reset();
      step = phase::released;
      break;
    case phase::released:
      if (backing() != baseline)
        return false;
      step = phase::done;
      return true;
    case phase::done:
      return true;
    }
    return false;
  }
};

class scenario {
  enum class phase {
    image,
    views,
    mapped,
    gap,
    first,
    pipeline,
    filled,
    second,
    moved_pipeline,
    results,
    complete
  };
  phase step = phase::image;
  gpu::buffer_request vertices;
  gpu::buffer allocation;
  gpu::texture_request image;
  gpu::texture texture;
  gpu::texture_view_request images[4];
  gpu::texture_view expanded, overlap;
  std::optional<gpu::submission> transfer;
  void upload(gpu::device& d, std::initializer_list<unsigned> levels) {
    auto batch = d.create_upload_batch().value();
    std::array<std::byte, 32 * 16 * 4> pixels{};
    for (auto mip : levels) {
      // 新范围的第一级改变采样结果，旧绑定仍须读取原来的第 2 级。
      pixels.fill(mip == 0 ? std::byte{128} : std::byte{});
      MATERIAL_CHECK(
          batch.upload_texture(texture.ref(), {mip, 0, 0, 0, 32u >> mip, 16u >> mip}, {}, pixels)
              .ok());
    }
    auto commands = std::move(batch).finish().value();
    auto submitted = d.default_queue().submit(commands);
    MATERIAL_CHECK(submitted.status == gpu::submit_status::accepted && submitted.observer);
    transfer = submitted.observer;
  }
  bool completed() {
    auto status = transfer->status();
    if (!status)
      return false;
    MATERIAL_CHECK(status->ok());
    transfer.reset();
    return true;
  }
  gpu::texture_view source, target;
  gpu::sampler_request filter;
  gpu::sampler sampler;
  std::optional<rd::material_instance> instance;
  gpu::bind_group_layout_request layout_request;
  gpu::bind_group_layout layout;
  gpu::bind_group_request group_request;
  gpu::command_buffer retry;
  std::optional<rd::prepared_material> candidate, late;
  std::optional<rd::material_instance> mapped;
  std::optional<rd::prepared_material> preparing_maps;
  std::optional<rd::draw_pipeline_request> resolving;
  gpu::graphics_pipeline pipeline;
  gpu::command_buffer old, auxiliary;
  std::optional<gpu::readback> red, blue, projected;
  template <class T> static bool collect(gpu::request<T>& request, T& owner) {
    if (!owner.empty())
      return true;
    auto ready = request.try_take();
    if (!ready)
      return false;
    MATERIAL_CHECK(ready->ok());
    owner = std::move(*ready).value();
    return true;
  }
  gpu::command_buffer draw(gpu::device& d, rd::material snapshot) {
    auto encoder = d.create_command_encoder().value();
    MATERIAL_CHECK(
        encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, snapshot.group())
            .ok());
    MATERIAL_CHECK(encoder.draw(pipeline.ref(), 3).ok());
    MATERIAL_CHECK(encoder.end_pass().ok());
    MATERIAL_CHECK(encoder.read_texture(target.ref()).ok());
    return std::move(encoder).finish().value();
  }

public:
  void start_before_loss(gpu::device& d) {
    instance.emplace(surface(true).with_program("auxiliary", surface()).value());
    MATERIAL_CHECK(instance->set(tint_id, caors::vec4{0, 0, 1, 1}).ok());
    start_recovery(d);
  }
  void on_loss(gpu::device& d) {
    MATERIAL_CHECK(d.close_status().device_lost());
    instance->detach_device();
    MATERIAL_CHECK(instance->pending_resources().size() == 2);
    MATERIAL_CHECK(instance->publish(d, std::move(*late)).error() == rd::material_issue::stale);
    late.reset();
  }
  void start_recovery(gpu::device& d) {
    MATERIAL_CHECK(instance && instance->has_override(tint_id).value());
    MATERIAL_CHECK(instance->prepare(d).failed());
    image = d.request_texture({4, 4, 1, 1, {}, gpu::texture_usage::sampled});
    filter = d.request_sampler();
  }
  bool recover(gpu::device& d, bool before_loss = false) {
    if (!candidate) {
      if (texture.empty()) {
        if (!collect(image, texture))
          return false;
        images[0] = d.request_texture_view(texture.ref());
      }
      if (!collect(images[0], source) || !collect(filter, sampler))
        return false;
      rd::material_resources inputs[] = {{image_id, source.ref()}, {sampler_id, sampler.ref()}};
      MATERIAL_CHECK(instance->edit(d, inputs).ok());
      MATERIAL_CHECK(instance->pending_resources().empty());
      source.reset();
      texture.reset();
      sampler.reset();
      candidate = instance->prepare(d).value();
    }
    auto published = instance->try_publish(d, *candidate);
    if (!published)
      return false;
    MATERIAL_CHECK(published->ok() && published->value().program("auxiliary").ok());
    MATERIAL_CHECK(std::get<caors::vec4>(instance->get(tint_id).value()) ==
                   caors::vec4(0, 0, 1, 1));
    candidate.reset();
    if (before_loss) {
      late = instance->prepare(d).value();
      return true;
    }
    instance.reset();
    std::puts("material-rebind-ok");
    return true;
  }
  void start(gpu::device& d) {
    auto usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
                 gpu::texture_usage::sampled | gpu::texture_usage::copy_dst;
    vertices = d.request_buffer({36, gpu::buffer_usage::vertex});
    image = d.request_texture({32, 16, 2, 4, {}, usage});
    filter = d.request_sampler();
    instance.emplace(surface());
    MATERIAL_CHECK(!instance->has_override(tint_id).value());
    MATERIAL_CHECK(instance->set(tint_id, caors::vec4{1, 0, 0, 1}).ok());
    MATERIAL_CHECK(instance->has_override(tint_id).value());
    MATERIAL_CHECK(instance->clear_override(tint_id).ok());
  }
  bool advance(gpu::device& d, gpu::device& peer) {
    auto q = d.default_queue();
    rd::material_resources resources[] = {{image_id, source.ref()}, {sampler_id, sampler.ref()}};
    switch (step) {
    case phase::image: {
      auto ready = image.try_take();
      if (!ready)
        return false;
      MATERIAL_CHECK(ready->ok());
      texture = std::move(*ready).value();
      images[0] = d.request_texture_view(texture.ref(), {2, 2, 0, 1});
      images[1] = d.request_texture_view(texture.ref(), {0, 1, 1, 1});
      images[2] = d.request_texture_view(texture.ref(), {0, 4, 0, 1});
      images[3] = d.request_texture_view(texture.ref(), {3, 1, 0, 1});
      gpu::binding_layout slots[] = {{0, gpu::binding_kind::texture, gpu::shader_stage::fragment},
                                     {1, gpu::binding_kind::texture, gpu::shader_stage::fragment}};
      layout_request = d.request_bind_group_layout(slots);
      upload(d, {2, 3, 0});
      step = phase::views;
      break;
    }
    case phase::views: {
      if (!collect(images[0], source) || !collect(images[1], target) || !collect(filter, sampler) ||
          !collect(vertices, allocation) || !collect(images[2], expanded) ||
          !collect(images[3], overlap) || !collect(layout_request, layout) || !completed())
        return false;
      using surface = rd::standard_surface;
      mapped.emplace(
          surface::create(portable::standard().find_program("standard", "mapped_mesh_mapped_ibl"))
              .value());
      rd::surface_map map{source.ref(), sampler.ref()};
      rd::surface_maps maps{map, map, map, map, map};
      auto revision = mapped->revision();
      MATERIAL_CHECK(surface::apply(d, *mapped, {}, maps).ok());
      MATERIAL_CHECK(mapped->revision() == revision + 1);
      MATERIAL_CHECK(surface::apply(d, *mapped, {}, maps).ok());
      MATERIAL_CHECK(mapped->revision() == revision + 1);
      mapped->detach_device();
      MATERIAL_CHECK(mapped->pending_resources().size() == 10);
      MATERIAL_CHECK(surface::apply(peer, *mapped, {}, maps).failed());
      MATERIAL_CHECK(mapped->pending_resources().size() == 10);
      maps.normal.reset();
      MATERIAL_CHECK(surface::apply(d, *mapped, {}, maps).ok());
      MATERIAL_CHECK(mapped->pending_resources().empty());
      MATERIAL_CHECK(!mapped->has_override(surface::normal_map).value());
      MATERIAL_CHECK(mapped->prepare(d).failed());
      auto before = mapped->revision();
      preparing_maps =
          surface::prepare(d, *mapped, {source.ref(), source.ref(), sampler.ref()}).value();
      maps.emission->sampler = {};
      MATERIAL_CHECK(surface::apply(d, *mapped, {.metallic = 1}, maps).failed());
      MATERIAL_CHECK(mapped->revision() == before);
      step = phase::mapped;
      break;
    }
    case phase::mapped: {
      auto ready = mapped->try_publish(d, *preparing_maps);
      if (!ready)
        return false;
      MATERIAL_CHECK(ready->ok() && d.contains(ready->value().group()));
      preparing_maps.reset();
      mapped.reset();
      // 两个只读范围有交集，后端不能重复转换第 2、3 级。
      gpu::binding entries[] = {{0, source.ref()}, {1, expanded.ref()}};
      group_request = d.request_bind_group(layout.ref(), entries);
      step = phase::gap;
      break;
    }
    case phase::gap: {
      gpu::bind_group inputs;
      if (!collect(group_request, inputs))
        return false;
      auto group = inputs.ref();
      auto encoder = d.create_command_encoder().value();
      MATERIAL_CHECK(
          encoder.begin_render_pass(overlap.ref(), gpu::attachment_load::clear, group).failed());
      MATERIAL_CHECK(
          encoder.begin_render_pass(target.ref(), gpu::attachment_load::clear, group).ok());
      MATERIAL_CHECK(encoder.end_pass().ok());
      retry = std::move(encoder).finish().value();
      auto denied = q.submit(retry);
      MATERIAL_CHECK(denied.status == gpu::submit_status::rejected_reusable &&
                     denied.issue == gpu::submit_issue::uninitialized_read);
      layout.reset();
      overlap.reset();
      resources[0] = {image_id, source.ref()};
      resources[1] = {sampler_id, sampler.ref()};
      MATERIAL_CHECK(instance->prepare(peer, resources).failed());
      MATERIAL_CHECK(instance->prepare(d).failed());
      auto abandoned = instance->prepare(d, resources);
      MATERIAL_CHECK(abandoned.ok());
      candidate = instance->prepare(d, resources).value();
      MATERIAL_CHECK(abandoned.value().poll(d).error() == rd::material_issue::stale);
      MATERIAL_CHECK(instance->publish(d, std::move(*candidate)).error() ==
                     rd::material_issue::not_ready);
      step = phase::first;
      break;
    }
    case phase::first:
    case phase::second:
    case phase::moved_pipeline: {
      if (step == phase::moved_pipeline) {
        auto result = resolving->try_take(d);
        if (!result)
          return false;
        MATERIAL_CHECK(result->ok());
        pipeline = std::move(*result).value();
      } else {
        auto published = instance->try_publish(d, *candidate);
        if (!published)
          return false;
        MATERIAL_CHECK(published->ok());
        MATERIAL_CHECK(published->value().group() == instance->current(d).value().group());
        MATERIAL_CHECK(instance->try_publish(d, *candidate)->error() == rd::material_issue::stale);
      }
      auto active = instance->current(d).value();
      MATERIAL_CHECK(instance->current(peer).failed());
      if (step == phase::first) {
        auto request = [&] {
          return rd::draw_pipeline_request::begin(d, active, gpu::texture_format::rgba8_unorm)
              .value();
        };
        auto cancelled = request();
        resolving = request();
        step = phase::pipeline;
      } else if (step == phase::second) {
        // 附加入口沿用原布局，但读取本次发布的蓝色覆盖和新视图。
        auto extra = active.program("auxiliary").value();
        MATERIAL_CHECK(extra.revision() == active.revision());
        MATERIAL_CHECK(extra.group() != active.group());
        auxiliary = draw(d, extra);
        // 换槽后重新解析管线。旧命令仍保活原管线和原绑定。
        resolving =
            rd::draw_pipeline_request::begin(d, active, gpu::texture_format::rgba8_unorm).value();
        step = phase::moved_pipeline;
      } else {
        MATERIAL_CHECK(instance->publish(d, std::move(*late)).error() == rd::material_issue::stale);
        MATERIAL_CHECK(instance->current(d).value().revision() == active.revision());
        auto scene_snapshot = [&]() {
          auto buffer = rd::geometry_buffer::adopt(d, std::move(allocation)).value();
          rd::vertex_stream streams[] = {{buffer, 0, 12}};
          rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
          auto geometry = rd::geometry::create(d, 3, streams, attrs).value();
          rd::primitive parts[] = {{geometry, 0, 3, 0}};
          auto model = rd::mesh::create(d, parts, 1).value();
          rd::object item;
          item.materials = {active};
          item.levels = {{0, {}}, {10, model}, {25, {}}, {40, model}};
          rd::scene world(1);
          std::array items{item, item, item, item, item};
          for (unsigned i = 0; i < items.size(); ++i) {
            items[i].world[3][0] = float(i);
            items[i].bounds = caors::math::sphere{{float(i), 0, 0}, 0.25f};
          }
          auto id = world.replace({1, 0}, items).value().front();
          auto snapshot = world.publish().value();
          // 两个视图共享同一对象。缺少第 2 级时向第 3 级回退，保留原始需求。
          caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                       {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
          rd::visibility game, debug;
          MATERIAL_CHECK(game.consume(snapshot, clip, {30, 0, 0}).ok());
          MATERIAL_CHECK(debug.consume(snapshot, clip, {0, 0, 0}).ok());
          MATERIAL_CHECK(game.visible().size() == 2 && game.visible()[0].resident == 3);
          rd::demand_source main, extra;
          auto cursor = main.cursor(), other = extra.cursor();
          auto normal = main.full(game).value(), fine = extra.full(debug).value();
          MATERIAL_CHECK(cursor.accept(normal, world) && other.accept(fine, world));
          MATERIAL_CHECK(normal.entries().size() == 2 && fine.entries().size() == 2);
          MATERIAL_CHECK(normal.entries()[0].id == id && fine.entries()[0].id == id);
          MATERIAL_CHECK(normal.entries()[0].desired == 2 && fine.entries()[0].desired == 0);
          auto delayed = extra.full(debug).value();
          debug = {};
          MATERIAL_CHECK(other.accept(extra.close().value(), world));
          MATERIAL_CHECK(!other.accept(delayed, world));
          auto remaining = main.partial(game, std::span(&id, 1)).value();
          MATERIAL_CHECK(cursor.accept(remaining, world) && remaining.entries().size() == 1);
          MATERIAL_CHECK(remaining.entries()[0].desired == 2);
          auto stale = main.full(game).value();
          rd::change changes[] = {{rd::operation::remove, id}};
          MATERIAL_CHECK(world.apply({1, 1}, changes).ok());
          MATERIAL_CHECK(!cursor.accept(stale, world));
          MATERIAL_CHECK(cursor.accept(main.close().value(), world));
          MATERIAL_CHECK(world.publish().error() == rd::scene_issue::capacity);
          MATERIAL_CHECK(!world.contains(id));
          return snapshot;
        }();
        rd::visibility camera;
        caors::math::frustum clip = {{{1, 0, 0}, 1},  {{-1, 0, 0}, 1}, {{0, 1, 0}, 1},
                                     {{0, -1, 0}, 1}, {{0, 0, 1}, 1},  {{0, 0, -1}, 1}};
        {
          // 相机只看到前两个物体，光源视图还必须收集画面外的投影物。
          rd::visibility receiver, light;
          MATERIAL_CHECK(receiver.consume(scene_snapshot, clip, {0, 0, 0}).ok());
          clip.right.distance = 4;
          MATERIAL_CHECK(light.consume(scene_snapshot, clip, {0, 0, 0}).ok());
          auto visible = rd::draw_list::collect(d, receiver).value();
          auto casters = rd::draw_list::collect(d, light).value();
          MATERIAL_CHECK(visible.packets().size() == 2 && casters.packets().size() == 5);
          MATERIAL_CHECK(casters.packets().back().id == scene_snapshot.objects()[4].id);
          MATERIAL_CHECK(receiver.demands().size() == 2 && light.demands().size() == 5);
        }
        MATERIAL_CHECK(camera.consume(scene_snapshot, clip, {0, 0, 0}).ok());
        MATERIAL_CHECK(camera.visible().size() == 5 && camera.visible()[0].resident == 1);
        MATERIAL_CHECK(camera.demands().size() == 5 && camera.demands()[0].desired == 0);
        rd::visibility distant;
        MATERIAL_CHECK(distant.consume(scene_snapshot, clip, {20, 0, 0}).ok());
        MATERIAL_CHECK(distant.demands().empty());
        rd::demand_source near_source, far_source;
        auto near_batch = near_source.full(camera).value();
        auto far_batch = far_source.full(distant).value();
        MATERIAL_CHECK(near_batch.entries().size() == 5 && far_batch.entries().size() == 5);
        MATERIAL_CHECK(near_batch.entries()[0].id == far_batch.entries()[0].id);
        MATERIAL_CHECK(near_batch.entries()[0].desired == 0 && far_batch.entries()[0].desired == 1);
        auto distant_list = rd::draw_list::collect(d, distant).value();
        MATERIAL_CHECK(distant_list.packets().size() == 5);
        MATERIAL_CHECK(distant_list.packets()[0].binding.revision() == active.revision());
        MATERIAL_CHECK(far_source.close().ok());
        distant = {};
        MATERIAL_CHECK(scene_snapshot.holders() == 2);
        auto& object = scene_snapshot.objects()[0].value;
        MATERIAL_CHECK(object.levels[1].resident->primitives()[0].source.valid_for(d));
        MATERIAL_CHECK(rd::draw_list::collect(peer, camera).failed());
        auto list = rd::draw_list::collect(d, camera).value();
        camera = {};
        std::optional<std::uint64_t> keys[] = {2, 1, {}, 0, 0};
        MATERIAL_CHECK(list.sort({}).failed());
        MATERIAL_CHECK(list.sort(keys).ok());
        MATERIAL_CHECK(list.packets()[0].world[3][0] == 1 && list.packets()[1].world[3][0] == 0);
        MATERIAL_CHECK(list.packets()[2].world[3][0] == 2 && list.packets()[3].world[3][0] == 3);
        MATERIAL_CHECK(list.batches(0).failed());
        const rd::instance_layout limit{80, 16, 175};
        auto groups = list.batches(limit).value();
        MATERIAL_CHECK(list.batches(2).value().size() == groups.size());
        MATERIAL_CHECK(groups.size() == 3 && groups[0].count == 2 && groups[2].first == 4 &&
                       groups[2].count == 1);
        MATERIAL_CHECK(list.pack_instances(limit, {0, 3}).failed());
        MATERIAL_CHECK(list.pack_instances(limit, {4, 2}).failed());
        MATERIAL_CHECK(list.pack_instances({64, 0, 319}).failed());
        MATERIAL_CHECK(list.pack_instances({64, 16, 400}).failed());
        auto packed = list.pack_instances({80, 16, 400}).value();
        MATERIAL_CHECK(packed.view().size() == 400);
        for (auto batch : groups) {
          auto part = list.pack_instances(limit, batch).value();
          MATERIAL_CHECK(part.view().size() == batch.count * limit.stride);
          MATERIAL_CHECK(std::memcmp(part.view().data(),
                                     packed.view().data() + batch.first * limit.stride,
                                     part.view().size()) == 0);
        }
        float x{};
        auto rows = list.pack_instances({80, 0, 160, rd::matrix_order::rows}, groups[1]).value();
        std::memcpy(&x, rows.view().data() + 12, 4);
        MATERIAL_CHECK(x == 2);
        std::memcpy(&x, packed.view().data() + 64, 4);
        MATERIAL_CHECK(x == 1 && packed.view()[0] == std::byte{});
        auto current = draw(d, list.packets()[0].binding);
        // 已录制的三份命令必须跨解绑继续使用原资源，待发布候选立即失效。
        auto stale = instance->prepare(d).value();
        instance->detach_device();
        MATERIAL_CHECK(instance->pending_resources().size() == 2);
        MATERIAL_CHECK(instance->publish(d, std::move(stale)).error() == rd::material_issue::stale);
        MATERIAL_CHECK(instance->current(d).failed());
        candidate.reset();
        late.reset();
        target.reset();
        pipeline.reset();
        auto a = q.submit(old), b = q.submit(current), c = q.submit(auxiliary);
        MATERIAL_CHECK(a.download && b.download && c.download);
        red = a.download;
        blue = b.download;
        projected = c.download;
        step = phase::results;
      }
      break;
    }
    case phase::pipeline: {
      if (pipeline.empty()) {
        auto result = resolving->try_take(d);
        if (!result)
          return false;
        MATERIAL_CHECK(result->ok());
        pipeline = std::move(*result).value();
        MATERIAL_CHECK(resolving->try_take(d)->failed());
        auto first = instance->current(d).value();
        // 缺级期间仍能使用连续尾部。另录一份跨越换版，验证旧绑定保活。
        auto preview = draw(d, first);
        MATERIAL_CHECK(q.submit(preview).status == gpu::submit_status::accepted);
        old = draw(d, first);
        MATERIAL_CHECK(instance->prepare(d).failed());
        MATERIAL_CHECK(instance->current(d).value().group() == first.group());
        late = instance->prepare(d, resources).value();
      }
      auto ready = late->poll(d);
      MATERIAL_CHECK(ready.ok());
      if (!ready.value())
        return false;
      upload(d, {1});
      step = phase::filled;
      break;
    }
    case phase::filled: {
      if (!completed())
        return false;
      MATERIAL_CHECK(q.submit(retry).status == gpu::submit_status::accepted);
      source = std::move(expanded);
      texture.reset();
      resources[0] = {image_id, source.ref()};
      // 两个材质独立捕获同一视图。第一次准备放弃后，原所有者释放不妨碍重试。
      rd::material_instance other(surface());
      MATERIAL_CHECK(other.edit(d, resources).ok());
      const rd::parameter_edit tint[] = {{tint_id, caors::vec4{0, 0, 1, 1}}};
      auto before = instance->revision();
      MATERIAL_CHECK(instance->edit(d, resources, tint).ok());
      MATERIAL_CHECK(instance->revision() == before + 1);
      MATERIAL_CHECK(instance->edit(d, resources, tint).ok());
      MATERIAL_CHECK(instance->revision() == before + 1);
      source.reset();
      sampler.reset();
      MATERIAL_CHECK(!d.contains(std::get<gpu::texture_view_ref>(resources[0].resource)));
      MATERIAL_CHECK(!d.contains(std::get<gpu::sampler_ref>(resources[1].resource)));
      MATERIAL_CHECK(other.prepare(d).ok());
      auto migration =
          instance->migrate(surface(true).with_program("auxiliary", surface()).value()).value();
      MATERIAL_CHECK(migration.applied && migration.retained.size() == 3);
      MATERIAL_CHECK(instance->prepare(d).ok());
      candidate = instance->prepare(d).value();
      auto prepared_revision = instance->revision();
      MATERIAL_CHECK(instance->edit(tint).ok());
      MATERIAL_CHECK(instance->revision() == prepared_revision);
      MATERIAL_CHECK(instance->edit(d, resources).failed());
      MATERIAL_CHECK(instance->prepare(peer).failed());
      step = phase::second;
      break;
    }
    case phase::results: {
      auto a = red->status(), b = blue->status(), c = projected->status();
      if (!a || !b || !c)
        return false;
      MATERIAL_CHECK(a->ok() && b->ok() && c->ok());
      auto pixel = [](auto& result) {
        auto bytes = result.value().bytes.view();
        MATERIAL_CHECK(bytes.size() == 32 * 16 * 4);
        return bytes.subspan(4 * (32 * 12 + 8), 4);
      };
      std::array<std::byte, 4> rgba{std::byte{255}, {}, {}, std::byte{255}};
      MATERIAL_CHECK(std::ranges::equal(pixel(*a), rgba));
      rgba = {{std::byte{0}, std::byte{128}, std::byte{127}, std::byte{255}}};
      MATERIAL_CHECK(std::ranges::equal(pixel(*b), rgba));
      MATERIAL_CHECK(std::ranges::equal(pixel(*c), rgba));
      projected.reset();
      std::puts("material-programs-ok");
      red.reset();
      blue.reset();
      step = phase::complete;
      std::puts("material-publication-ok");
      std::puts("streaming-mips-lod-ok");
      return true;
    }
    case phase::complete:
      return true;
    }
    return false;
  }
};
#undef MATERIAL_CHECK
} // namespace material_test
