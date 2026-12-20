// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifdef CAORS_PROFILE_TRACY
#include <caors/profiling/profiling.h>
#endif
#include "graph_case.h"
#include "mask_case.h"
#include "material_case.h"
#include "unlit_case.h"
#ifdef GPU_TEST_IMGUI
#include <granit/integrations/imgui/renderer.h>
#endif
#include <granit/gpu/shader_library.h>
#include <granit/gpu/surface_source.h>
#ifdef GPU_TEST_SDL3
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <granit/integrations/sdl3/gpu_surface.h>
namespace sdl = granit::integration::sdl3;
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(GPU_TEST_XCB)
#include <xcb/xcb.h>
#endif

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <granit/render_graph/graph.h>
#include <granit/rendering/geometry.h>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <thread>
#endif

namespace {
namespace gpu = granit::gpu;
namespace rg = granit::render_graph;
namespace rd = granit::rendering;

#define CHECK_STEP(expr)                                                                           \
  do {                                                                                             \
    if (!(expr)) {                                                                                 \
      std::fprintf(stderr, "failed: %s\n", #expr);                                                 \
      std::abort();                                                                                \
    }                                                                                              \
  } while (false)

// 单项完成与队列连续前缀分别观察。
bool observe(gpu::queue target, gpu::submission submitted) {
  auto ui = submitted;
  auto done = ui.status();
  auto prefix = target.reached(submitted.point());
  return done && !done->failed() && !prefix.failed() && prefix.value();
}

// 对应 shader.comp。用 glslc --target-env=vulkan1.3 -O 编译并用 spirv-val 校验。
// 固定样例避免向安装消费者引入宿主工具链。
constexpr std::uint32_t compute_words[] = {
    0x07230203u, 0x00010600u, 0x000d000bu, 0x00000006u, 0x00000000u, 0x00020011u, 0x00000001u,
    0x0006000bu, 0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu,
    0x00000000u, 0x00000001u, 0x0005000fu, 0x00000005u, 0x00000004u, 0x6e69616du, 0x00000000u,
    0x00060010u, 0x00000004u, 0x00000011u, 0x00000001u, 0x00000001u, 0x00000001u, 0x00020013u,
    0x00000002u, 0x00030021u, 0x00000003u, 0x00000002u, 0x00050036u, 0x00000002u, 0x00000004u,
    0x00000000u, 0x00000003u, 0x000200f8u, 0x00000005u, 0x000100fdu, 0x00010038u};
constexpr std::string_view compute_text = "@compute @workgroup_size(1) fn main() {}";
// 分多轮取值，先到的结果保留到其余请求完成。
template <class T> bool collect(gpu::request<T>& pending, T& owner) {
  if (!owner.empty())
    return true;
  auto value = pending.try_take();
  if (!value)
    return false;
  CHECK_STEP(value->ok());
  owner = std::move(*value).value();
  return true;
}
#ifdef GRANIT_TEST_RELOAD_STAGES
// 只有 CPU 制品和实例跨设备。每次重建重新准备并发布，旧快照保留到新候选就绪。
struct reload_case {
  gpu::shader_library original = gpu::shader_library::load_encoded(reload_stages::original).value();
  gpu::shader_library updated = gpu::shader_library::load_encoded(reload_stages::updated).value();

  static rd::material_template definition(const gpu::shader_library& lib, unsigned slot) {
    rd::parameter_desc fields[] = {{7, "color", "tint", caors::vec4{0, 1, 0, 1}}};
    return rd::material_template::create({.family = slot ? "accent" : "base",
                                          .library = lib,
                                          .shader = "fs",
                                          .entry = "fs",
                                          .binding = 0,
                                          .parameters = fields})
        .value();
  }
  rd::material_instance instances[2]{rd::material_instance{definition(original, 0)},
                                     rd::material_instance{definition(original, 1)}};
  std::optional<rd::prepared_material> pending[2];
  std::optional<rd::draw_pipeline_request> resolving;
  gpu::graphics_pipeline pipeline, previous;
  std::array<std::optional<rd::draw_pipeline_request>, 3> overrides;
  std::array<gpu::graphics_pipeline, 2> specialized;
  gpu::texture_request allocating;
  std::optional<gpu::texture_view_request> viewing;
  gpu::texture_view target;
  gpu::buffer_request vertices;
  rd::mesh model;
  rd::scene world{2};
  rd::object_id ids[2];
  std::array<rd::visibility, 2> retained;
  struct sample {
    gpu::readback pixels;
    unsigned mask;
  };
  std::vector<sample> samples;
  unsigned round{};

  void start(gpu::device& d) {
    if (!round) {
      CHECK_STEP(instances[0].set(7, caors::vec4{1, 0, 0, 1}).ok());
      CHECK_STEP(instances[1].set(7, caors::vec4{1, 1, 0, 1}).ok());
    }
    for (unsigned i = 0; i < 2; ++i) {
      if (round)
        CHECK_STEP(instances[i].current(d).failed());
      pending[i] = instances[i].prepare(d).value();
    }
    vertices = d.request_buffer({36, gpu::buffer_usage::vertex});
    allocating = d.request_texture(
        {4, 4, 1, 1, {}, gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src});
  }

  std::array<rd::visibility, 2> publish(gpu::device& d) {
    std::array<rd::object, 2> objects;
    for (unsigned i = 0; i < 2; ++i) {
      auto& item = objects[i];
      float x = i ? 2.0f : -2.0f;
      item.world[3][0] = x;
      item.bounds = caors::math::sphere{{x, 0, 0}, 0.25f};
      item.levels = {{0, model}};
      item.materials = {instances[i].current(d).value()};
    }
    if (round == 1) {
      rd::change changes[] = {{rd::operation::update, ids[0], objects[0]},
                              {rd::operation::update, ids[1], objects[1]}};
      CHECK_STEP(world.apply({1, 1}, changes).ok());
    } else {
      auto created = world.replace({1, 0}, objects).value();
      CHECK_STEP(created.size() == 2);
      std::copy(created.begin(), created.end(), ids);
    }
    auto snapshot = world.publish().value();
    std::array<rd::visibility, 2> views;
    for (unsigned i = 0; i < 2; ++i) {
      float x = objects[i].world[3][0];
      caors::math::frustum clip = {{{1, 0, 0}, 1 - x}, {{-1, 0, 0}, 1 + x}, {{0, 1, 0}, 1},
                                   {{0, -1, 0}, 1},    {{0, 0, 1}, 1},      {{0, 0, -1}, 1}};
      CHECK_STEP(views[i].consume(snapshot, clip, {x, 0, 0}).ok());
    }
    return views;
  }

  void draw(gpu::device& d, const std::array<rd::visibility, 2>& views,
            const gpu::graphics_pipeline& selected, bool updated_color, bool eight = false) {
    for (unsigned i = 0; i < 2; ++i) {
      auto list = rd::draw_list::collect(d, views[i]).value();
      CHECK_STEP(list.packets().size() == 1);
      auto& packet = list.packets().front();
      CHECK_STEP(packet.id == ids[i]);
      auto current = instances[i].current(d).value();
      CHECK_STEP((packet.binding.group() == current.group()) == (round == 0 || updated_color));
      // 顶点由 VertexID 生成，视图决定对象，绘制范围和绑定取自同一个快照。
      auto encoder = d.create_command_encoder().value();
      CHECK_STEP(
          encoder
              .begin_render_pass(target.ref(), gpu::attachment_load::clear, packet.binding.group())
              .ok());
      CHECK_STEP(encoder.draw(selected.ref(), packet.part.count).ok());
      CHECK_STEP(encoder.end_pass().ok());
      CHECK_STEP(encoder.read_texture(target.ref()).ok());
      auto commands = std::move(encoder).finish().value();
      auto sent = d.default_queue().submit(commands);
      CHECK_STEP(sent.status == gpu::submit_status::accepted && sent.download);
      // 从低位到高位为 RGBA。原版红、黄，更新后蓝、品红。
      auto mask = updated_color ? (i ? 13u : 12u) : (i ? 11u : 9u);
      samples.push_back({*sent.download, eight ? 14u : mask});
    }
  }

  bool advance(gpu::device& d) {
    if (model.primitives().empty()) {
      auto result = vertices.try_take();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto buffer = rd::geometry_buffer::adopt(d, std::move(*result).value()).value();
      rd::vertex_stream streams[] = {{buffer, 0, 12}};
      rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
      auto geometry = rd::geometry::create(d, 3, streams, attrs).value();
      rd::primitive parts[] = {{geometry, 0, 3, 0}};
      model = rd::mesh::create(d, parts, 1).value();
    }
    if (target.empty()) {
      if (!viewing) {
        auto image = allocating.try_take();
        if (!image)
          return false;
        CHECK_STEP(image->ok());
        viewing = d.request_texture_view(image->value().ref());
      }
      if (!collect(*viewing, target))
        return false;
      viewing.reset();
    }
    if (pending[0]) {
      bool complete = true;
      for (auto& candidate : pending) {
        auto ready = candidate->poll(d);
        CHECK_STEP(ready.ok());
        complete &= ready.value();
      }
      if (!complete)
        return false;
      for (unsigned i = 0; i < 2; ++i) {
        CHECK_STEP(instances[i].publish(d, std::move(*pending[i])).ok());
        pending[i].reset();
      }
      auto& library = round ? updated : original;
      if (!round) {
        auto* shader = library.find("fs", gpu::target_shader_format());
        CHECK_STEP(shader);
        auto* entry = shader->reflection.find("fs", gpu::shader_stage::fragment);
        CHECK_STEP(entry && entry->constants.size() == 1);
        CHECK_STEP(entry->constants.front().default_value == 4);
        CHECK_STEP(!entry->specialize("vertex_shift", 8));
        // 请求返回后复用同一块栈内存。编号从当前目标制品反射取得。
        gpu::pipeline_constant value{};
        for (unsigned i = 0; i < overrides.size(); ++i) {
          // 第三个请求使用合法范围内、模块未声明的编号。
          auto resolved = entry->specialize("sample_count", i == 0 ? 4 : 8);
          CHECK_STEP(resolved);
          value = *resolved;
          if (i == 2)
            value.id ^= 1u;
          overrides[i] =
              rd::draw_pipeline_request::begin(d, instances[0].current(d).value(), library, "vs",
                                               "vs", gpu::texture_format::rgba8_unorm, {}, {}, {},
                                               {{}, std::span(&value, 1)})
                  .value();
        }
      }
      resolving = rd::draw_pipeline_request::begin(d, instances[0].current(d).value(), library,
                                                   "vs", "vs", gpu::texture_format::rgba8_unorm)
                      .value();
    }
    bool waiting = false;
    for (unsigned i = 0; i < overrides.size(); ++i) {
      if (!overrides[i])
        continue;
      auto result = overrides[i]->try_take(d);
      if (!result) {
        waiting = true;
        continue;
      }
      if (i == 2) {
        CHECK_STEP(result->failed());
      } else {
        CHECK_STEP(result->ok());
        specialized[i] = std::move(*result).value();
      }
      overrides[i].reset();
    }
    if (waiting)
      return false;
    if (resolving) {
      auto result = resolving->try_take(d);
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      pipeline = std::move(*result).value();
      resolving.reset();
      if (!round) {
        auto invalid =
            rd::draw_pipeline_request::begin(d, instances[0].current(d).value(), updated, "vs",
                                             "missing", gpu::texture_format::rgba8_unorm);
        CHECK_STEP(invalid.failed());
      }
      auto views = publish(d);
      draw(d, views, pipeline, round != 0);
      if (!round) {
        draw(d, views, specialized[0], false);
        draw(d, views, specialized[1], false, true);
        specialized = {};
        retained = std::move(views);
      }
      if (round == 1) {
        CHECK_STEP(retained[0].source()->revision() < views[0].source()->revision());
        CHECK_STEP(world.stats().live == 2);
        // 新版已经提交，再从旧视图收集，防止原地覆盖参数或读到最新绑定。
        draw(d, retained, previous, false);
        retained = {};
        previous.reset();
        CHECK_STEP(world.stats().live == 1);
      }
    }
    for (auto& sample : samples) {
      auto result = sample.pixels.status();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto bytes = result->value().bytes.view();
      CHECK_STEP(bytes.size() == 64);
      for (std::size_t i = 0; i < bytes.size(); ++i)
        CHECK_STEP(bytes[i] == ((sample.mask & (1u << (i % 4))) ? std::byte{255} : std::byte{}));
    }
    samples.clear();
    if (++round == 1) {
      std::puts("pipeline-specialization-ok");
      previous = std::move(pipeline);
      for (unsigned i = 0; i < 2; ++i) {
        auto active = instances[i].current(d).value();
        auto migration = instances[i].migrate(definition(updated, i)).value();
        CHECK_STEP(migration.applied && migration.retained.size() == 1);
        if (i)
          CHECK_STEP(instances[i].set(7, caors::vec4{1, 0, 1, 1}).ok());
        pending[i] = instances[i].prepare(d).value();
        CHECK_STEP(instances[i].current(d).value().group() == active.group());
      }
      return false;
    }
    world = rd::scene{2};
    model = {};
    pipeline.reset();
    target.reset();
    if (round == 2)
      std::puts("scene-reload-ok");
    std::puts(round == 2 ? "shader-update-ok" : "device-rebuild-ok");
    return true;
  }
};
#endif
struct binding_case {
  gpu::sampler_request compare_request;
  gpu::sampler comparison;
  gpu::texture_view_request view_request;
  gpu::texture_view view;
  gpu::sampler_request sampler_request;
  gpu::sampler sampler;
  gpu::buffer_request buffer_request;
  gpu::buffer buffer;
  gpu::bind_group_layout_request first_request, second_request;
  gpu::bind_group_layout first, second;
  gpu::bind_group_request graphics_request, compute_request;
  gpu::bind_group graphics, compute;
  gpu::pipeline_layout_request pipeline_request;
  gpu::pipeline_layout pipeline;
  std::uint64_t uniform_offset{};
  void start(gpu::device& device) {
    auto limits = device.binding_limits();
    CHECK_STEP(limits.max_groups >= 2 && limits.max_bindings_per_group > 3);
    CHECK_STEP(limits.max_uniform_binding_size >= 64 && limits.max_storage_binding_size >= 512);
    CHECK_STEP(limits.uniform_offset_alignment && limits.storage_offset_alignment);
    uniform_offset = limits.uniform_offset_alignment;
    gpu::binding_layout fields[] = {
        {3, gpu::binding_kind::texture_2d, gpu::shader_stage::fragment},
        {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::vertex, 64, true},
        {1, gpu::binding_kind::sampler, gpu::shader_stage::fragment}};
    first_request = device.request_bind_group_layout(fields);
    fields[0].binding = 0;
    auto duplicate = device.request_bind_group_layout(fields).try_take();
    CHECK_STEP(duplicate && duplicate->failed());
    gpu::binding_layout storage[] = {
        {0, gpu::binding_kind::storage_buffer, gpu::shader_stage::compute, 16}};
    second_request = device.request_bind_group_layout(storage);
    sampler_request = device.request_sampler();
    compare_request = device.request_sampler({.compare = gpu::compare_mode::less_equal});
    CHECK_STEP(device.request_sampler({.compare = static_cast<gpu::compare_mode>(255)})
                   .try_take()
                   ->failed());
    buffer_request = device.request_buffer(
        {512 + uniform_offset, gpu::buffer_usage::uniform | gpu::buffer_usage::storage});
  }
  bool bind(gpu::device& device, gpu::device& peer) {
    if (!collect(compare_request, comparison) || !collect(first_request, first) ||
        !collect(second_request, second) || !collect(sampler_request, sampler) ||
        !collect(buffer_request, buffer) || !collect(view_request, view))
      return false;
    gpu::binding entries[] = {
        {1, sampler.ref()}, {3, view.ref()}, {0, buffer.ref(), uniform_offset, 64}};
    CHECK_STEP(peer.request_bind_group(first.ref(), entries).try_take()->failed());
    CHECK_STEP(device.request_bind_group(first.ref(), {}).try_take()->failed());
    entries[0] = {1, comparison.ref()};
    CHECK_STEP(device.request_bind_group(first.ref(), entries).try_take()->failed());
    comparison.reset();
    entries[0] = {1, sampler.ref()};
    graphics_request = device.request_bind_group(first.ref(), entries);
    if (uniform_offset > 1) {
      entries[2] = {0, buffer.ref(), uniform_offset - 1, 64};
      CHECK_STEP(device.request_bind_group(first.ref(), entries).try_take()->failed());
    }
    entries[2] = {0, buffer.ref(), 0, 32};
    CHECK_STEP(device.request_bind_group(first.ref(), entries).try_take()->failed());
    gpu::binding storage[] = {{0, buffer.ref(), 0, 512}};
    compute_request = device.request_bind_group(second.ref(), storage);
    gpu::bind_group_layout_ref groups[] = {first.ref(), second.ref()};
    gpu::shader_binding required[] = {
        {1, 0, gpu::binding_kind::storage_buffer, gpu::shader_stage::compute, 16}};
    pipeline_request = device.request_pipeline_layout(groups, required);
    std::swap(groups[0], groups[1]);
    auto wrong = device.request_pipeline_layout(groups, required).try_take();
    CHECK_STEP(wrong && wrong->failed() &&
               wrong->error().stage == gpu::request_stage::pipeline_layout);
    buffer.reset();
    CHECK_STEP(device.request_bind_group(second.ref(), storage).try_take()->failed());
    sampler.reset();
    view.reset();
    first.reset();
    second.reset();
    return true;
  }
  bool done(gpu::device& device, gpu::device& peer) {
    if (!collect(graphics_request, graphics) || !collect(compute_request, compute) ||
        !collect(pipeline_request, pipeline))
      return false;
    CHECK_STEP(device.contains(graphics.ref()) && !peer.contains(graphics.ref()));
    CHECK_STEP(device.contains(compute.ref()) && !peer.contains(pipeline.ref()));
    graphics.reset();
    compute.reset();
    CHECK_STEP(device.contains(pipeline.ref()));
    pipeline.reset();
    return true;
  }
};
struct pipeline_case {
  std::optional<gpu::capture_id> capture;
  bool measured(gpu::device& d) {
    if (!capture)
      return true;
    auto stats = d.profiling_statistics();
    if (stats.pending_scopes)
      return false;
    CHECK_STEP(!stats.capturing && !stats.invalid_samples && !stats.discarded_samples);
    CHECK_STEP(d.collect_profiles({}).has_more);
    gpu::profile_sample out[16];
    auto batch = d.collect_profiles(out);
    CHECK_STEP(!batch.has_more && batch.count == stats.accepted_scopes);
    unsigned render_count{}, compute_count{};
    for (std::size_t i = 0; i < batch.count; ++i) {
      auto& s = out[i];
      CHECK_STEP(s.capture == *capture && s.duration && s.submission);
#ifdef CAORS_PROFILE_TRACY
      // 横轴是发布时刻。每个真实通道只发布一次，不对无效样本补零。
      if (s.kind == gpu::profile_kind::render) {
        CAORS_PROFILE_PLOT("GPU Render (ns)", s.duration->count());
      } else if (s.kind == gpu::profile_kind::compute) {
        CAORS_PROFILE_PLOT("GPU Compute (ns)", s.duration->count());
      }
#endif
      if (s.kind == gpu::profile_kind::render)
        ++render_count;
      if (s.kind == gpu::profile_kind::compute)
        ++compute_count;
      std::printf("gpu-duration %s %lld ns\n", s.name.data(),
                  static_cast<long long>(s.duration->count()));
    }
    CHECK_STEP(render_count == 4 && compute_count == 1);
    CHECK_STEP(!d.collect_profiles(out).count);
    std::puts("gpu-timestamps-ok");
    capture.reset();
    return true;
  }
  std::optional<gpu::readback> pixels, values, sampled;
  gpu::buffer_request tint_request;
  gpu::buffer tint;
  gpu::sampler_request filter_request;
  gpu::sampler filter;
  gpu::bind_group_layout_request inputs_request, reordered_request;
  gpu::bind_group_layout inputs, reordered;
  gpu::pipeline_layout_request equivalent_request;
  gpu::pipeline_layout equivalent;
  gpu::bind_group_request sampling_requests[2];
  gpu::bind_group sampling[2];
  caors::shared_byte_buffer saved;
  bool verified() {
    auto image = pixels->status();
    auto result = values->status();
    auto second = sampled->status();
    if (!image || !result || !second)
      return false;
    CHECK_STEP(image->ok() && result->ok());
    auto& data = image->value();
    CHECK_STEP(data.width == 32 && data.height == 16 && data.bytes.view().size() == 32 * 16 * 4);
    auto pixel = [&](unsigned x, unsigned y) {
      std::array<std::byte, 4> color{};
      std::memcpy(color.data(), data.bytes.view().data() + 4 * (y * 32 + x), 4);
      return color;
    };
    std::array<std::byte, 4> red{std::byte{255}, {}, {}, std::byte{255}}, black{};
    if (format == gpu::texture_format::bgra8_unorm)
      std::swap(red[0], red[2]);
    CHECK_STEP(pixel(8, 12) == red && pixel(8, 3) == black && pixel(31, 15) == black);
    CHECK_STEP(second->ok() && second->value().bytes.view().size() == 32 * 16 * 4);
    auto green = second->value().bytes.view().subspan(4 * (12 * 32 + 8), 4);
    CHECK_STEP(green[0] == std::byte{} && green[1] == std::byte{255} && green[2] == std::byte{} &&
               green[3] == std::byte{255});
    sampled.reset();
    saved = result->value().bytes;
    CHECK_STEP(saved.view().size() == 48);
    std::uint32_t words[12]{};
    std::memcpy(words, saved.view().data(), sizeof words);
    for (unsigned i = 0; i < 8; ++i)
      CHECK_STEP(words[i] == (i + 7) * 3 + i % 4 + (i / 4) * 2);
    for (unsigned i = 8; i < 12; ++i)
      CHECK_STEP(words[i] == i + 7);
    pixels.reset();
    values.reset();
    return true;
  }
  gpu::buffer_request allocating;
  gpu::buffer storage;
  gpu::bind_group_request binding_request;
  gpu::bind_group binding;
  gpu::texture_view_request colors[2];
  gpu::texture_view targets[2];
  gpu::shader_reflection reflected;
  gpu::shader_module_request vs, fs, cs, peer_cs;
  gpu::shader_module peer_compute;
  gpu::shader_module vertex, fragment, compute;
  gpu::bind_group_layout_request group_requests[2];
  gpu::bind_group_layout groups[2];
  gpu::pipeline_layout_request layouts[3];
  gpu::pipeline_layout owners[3];
  gpu::compute_pipeline_request valid, duplicate, rejected[5];
  gpu::texture_format format{};
  gpu::graphics_pipeline_request draw, duplicate_draw, wrong_draw;
  gpu::graphics_pipeline mismatch;
  gpu::graphics_pipeline graphics, extra_graphics;
  gpu::compute_pipeline kernel, extra_kernel, empty_kernel;
  gpu::shader_module_request simple;
  gpu::shader_module simple_shader;
  std::uint32_t tint_offset[1]{}, storage_offset{};
  gpu::bind_group_layout_request dynamic_request;
  gpu::bind_group_layout dynamic_group;
  gpu::pipeline_layout_request extra[3];
  gpu::pipeline_layout additional[3];
  gpu::compute_pipeline_request unbound;
  unsigned checked{};
  void start(gpu::device& d, gpu::device& peer) {
#ifdef __EMSCRIPTEN__
    simple = d.request_shader_module(gpu::shader_code::wgsl(portable::empty_text));
    vs = d.request_shader_module(gpu::shader_code::wgsl(portable::triangle_text));
    fs = d.request_shader_module(gpu::shader_code::wgsl(portable::sample_text));
#else
    simple = d.request_shader_module(gpu::shader_code::validated_spirv(portable::empty_words));
    vs = d.request_shader_module(gpu::shader_code::validated_spirv(portable::triangle_words));
    fs = d.request_shader_module(gpu::shader_code::validated_spirv(portable::sample_words));
#endif
    gpu::shader_artifact artifacts[] = {portable::dynamic_artifact("scale")};
    auto library = gpu::shader_library::load(artifacts).value();
    auto* selected = library.find("scale", gpu::target_shader_format());
    CHECK_STEP(selected);
    reflected = selected->reflection;
    CHECK_STEP(d.check_shader_bindings(reflected.entries()).ok());
    cs = d.request_shader_module(selected->code);
    CHECK_STEP(peer.check_shader_bindings(reflected.entries()).ok());
    peer_cs = peer.request_shader_module(selected->code);
    gpu::binding_layout field[] = {
        {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::compute, 16, true}};
    dynamic_request = d.request_bind_group_layout(field);
    auto limits = d.binding_limits();
    tint_offset[0] = static_cast<std::uint32_t>(limits.uniform_offset_alignment) * 16;
    storage_offset = static_cast<std::uint32_t>(limits.storage_offset_alignment) * 16;
    tint_request = d.request_buffer(
        {tint_offset[0] + 16, gpu::buffer_usage::uniform | gpu::buffer_usage::copy_dst});
    filter_request = d.request_sampler();
    gpu::binding_layout fields[] = {
        {0, gpu::binding_kind::uniform_buffer, gpu::shader_stage::fragment, 16, true},
        {1, gpu::binding_kind::texture_2d, gpu::shader_stage::fragment},
        {2, gpu::binding_kind::sampler, gpu::shader_stage::fragment}};
    auto abandoned = d.request_bind_group_layout(fields);
    inputs_request = d.request_bind_group_layout(fields);
    std::swap(fields[0], fields[2]);
    reordered_request = d.request_bind_group_layout(fields);
    abandoned.cancel();
    allocating = d.request_buffer({storage_offset + 48, gpu::buffer_usage::storage |
                                                            gpu::buffer_usage::copy_dst |
                                                            gpu::buffer_usage::copy_src});
    for (unsigned i = 0; i < 2; ++i) {
      gpu::binding_layout fields[] = {
          {3, gpu::binding_kind::uniform_buffer, gpu::shader_stage::compute, 16, true},
          {0, gpu::binding_kind::storage_buffer, gpu::shader_stage::compute, 16u >> i, true}};
      group_requests[i] = d.request_bind_group_layout(fields);
    }
  }
  bool prepare(gpu::device& d) {
    for (unsigned i = 0; i < 2; ++i)
      if (!collect(group_requests[i], groups[i]))
        return false;
    if (!collect(inputs_request, inputs) || !collect(reordered_request, reordered) ||
        !collect(tint_request, tint) || !collect(filter_request, filter) ||
        !collect(colors[0], targets[0]) || !collect(colors[1], targets[1]))
      return false;
    if (!collect(dynamic_request, dynamic_group) || !collect(allocating, storage))
      return false;
    gpu::binding entries[] = {{3, tint.ref(), tint_offset[0], 16}, {0, storage.ref(), 0, 32}};
    gpu::bind_group_layout_ref two[] = {groups[0].ref(), groups[1].ref()},
                               dyn[] = {dynamic_group.ref()};
    extra[0] = d.request_pipeline_layout({});
    extra[1] = d.request_pipeline_layout(two);
    extra[2] = d.request_pipeline_layout(dyn);
    dynamic_group.reset();
    binding_request = d.request_bind_group(groups[0].ref(), entries);
    for (unsigned i = 0; i < 2; ++i) {
      gpu::bind_group_layout_ref refs[] = {groups[i].ref()};
      auto* entry = reflected.find("main", gpu::shader_stage::compute);
      CHECK_STEP(entry && entry->members.front().stride == 16 && !entry->members.front().count);
      if (i == 1)
        CHECK_STEP(d.request_pipeline_layout(refs, entry->bindings).try_take()->failed());
      layouts[i] = i == 0 ? d.request_pipeline_layout(refs, entry->bindings)
                          : d.request_pipeline_layout(refs);
      groups[i].reset();
    }
    for (unsigned i = 0; i < 2; ++i) {
      gpu::binding declared[] = {
          {0, tint.ref(), 0, 16}, {1, targets[1 - i].ref()}, {2, filter.ref()}};
      sampling_requests[i] = d.request_bind_group(inputs.ref(), declared);
    }
    filter.reset();
    // 绑定组与实际绘制的管线分别使用顺序不同的等价布局。
    gpu::bind_group_layout_ref refs[] = {inputs.ref(), inputs.ref()};
    equivalent_request = d.request_pipeline_layout(refs);
    auto stale = inputs.ref();
    CHECK_STEP(stale != reordered.ref());
    inputs.reset();
    CHECK_STEP(!d.contains(stale) && d.contains(reordered.ref()));
    CHECK_STEP(d.request_pipeline_layout(refs).try_take()->failed());
    refs[0] = refs[1] = reordered.ref();
    layouts[2] = d.request_pipeline_layout(refs);
    reordered.reset();
    return true;
  }
  bool create(gpu::device& d, gpu::device& peer) {
    if (!collect(vs, vertex) || !collect(fs, fragment) || !collect(cs, compute))
      return false;
    for (unsigned i = 0; i < 3; ++i)
      if (!collect(layouts[i], owners[i]))
        return false;
    if (!collect(simple, simple_shader))
      return false;
    for (unsigned i = 0; i < 3; ++i)
      if (!collect(extra[i], additional[i]))
        return false;
    if (!collect(equivalent_request, equivalent))
      return false;
    if (!collect(peer_cs, peer_compute))
      return false;
    // 两个请求共享已释放的 CPU 库输入，模块身份和释放仍各自归属设备。
    const auto peer_id = peer_compute.ref();
    CHECK_STEP(peer.contains(peer_id) && !d.contains(peer_id));
    CHECK_STEP(d.contains(compute.ref()) && !peer.contains(compute.ref()));
    peer_compute.reset();
    CHECK_STEP(!peer.contains(peer_id) && d.contains(compute.ref()));
    auto stale = equivalent.ref();
    CHECK_STEP(stale != owners[2].ref());
    equivalent.reset();
    CHECK_STEP(!d.contains(stale) && d.contains(owners[2].ref()));
    auto layout = owners[0].ref();
    std::string name = "main";
    gpu::shader_entry entry{compute.ref(), name};
    CHECK_STEP(peer.request_compute_pipeline(layout, entry).try_take()->failed());
    CHECK_STEP(d.request_compute_pipeline(layout, {compute.ref(), std::string_view("main\0x", 6)})
                   .try_take()
                   ->failed());
    rejected[0] = d.request_compute_pipeline(layout, {vertex.ref(), name});
    rejected[1] = d.request_compute_pipeline(layout, {compute.ref(), "missing"});
    rejected[2] = d.request_compute_pipeline(owners[1].ref(), entry);
    rejected[3] = d.request_compute_pipeline(additional[0].ref(), entry);
    rejected[4] = d.request_compute_pipeline(additional[2].ref(), entry);
    for (auto ref : {additional[1].ref(), owners[2].ref()}) {
      auto bad = d.request_compute_pipeline(ref, entry).try_take();
      CHECK_STEP(bad && bad->failed() &&
                 bad->error().reason.code() == caors::make_error_code(caors::errc::unsupported));
    }
    unbound = d.request_compute_pipeline(additional[0].ref(), {simple_shader.ref(), name});
    for (auto& item : additional)
      item.reset();
    simple_shader.reset();
    auto cancelled = d.request_compute_pipeline(layout, entry);
    cancelled.cancel();
    CHECK_STEP(cancelled.try_take()->failed());
    valid = d.request_compute_pipeline(layout, entry, gpu::pipeline_use::warmup);
    duplicate = d.request_compute_pipeline(layout, entry);
    gpu::graphics_pipeline_desc desc{owners[2].ref(), {vertex.ref(), name}, {fragment.ref(), name}};
    auto writable = desc;
    writable.layout = layout;
    auto bad_graphics = d.request_graphics_pipeline(writable).try_take();
    CHECK_STEP(bad_graphics && bad_graphics->failed() &&
               bad_graphics->error().reason.code() ==
                   caors::make_error_code(caors::errc::unsupported));
    desc.color = format == gpu::texture_format::rgba8_unorm ? gpu::texture_format::bgra8_unorm
                                                            : gpu::texture_format::rgba8_unorm;
    wrong_draw = d.request_graphics_pipeline(desc);
    desc.color = format;
    draw = d.request_graphics_pipeline(desc, gpu::pipeline_use::normal, "Viewer triangle");
    duplicate_draw = d.request_graphics_pipeline(desc, gpu::pipeline_use::warmup, "Alias");
    desc.samples = 4;
    CHECK_STEP(d.request_graphics_pipeline(desc).try_take()->failed());
    name[0] = 'X';
    for (auto& owner : owners)
      owner.reset();
    vertex.reset();
    fragment.reset();
    compute.reset();
    return true;
  }
  bool done(gpu::device& d, gpu::device& peer) {
    while (checked < 5) {
      auto value = rejected[checked].try_take();
      if (!value)
        return false;
      CHECK_STEP(value->failed() && value->error().stage == gpu::request_stage::compute_pipeline);
      ++checked;
    }
    if (!collect(sampling_requests[0], sampling[0]) ||
        !collect(sampling_requests[1], sampling[1]) || !collect(binding_request, binding))
      return false;
    if (!collect(unbound, empty_kernel) || !collect(valid, kernel) || !collect(draw, graphics) ||
        !collect(wrong_draw, mismatch) || !collect(duplicate, extra_kernel) ||
        !collect(duplicate_draw, extra_graphics))
      return false;
    if (d.pipeline_limits().driver_cache) {
      auto snapshot = d.export_driver_cache();
      CHECK_STEP(snapshot.ok());
      auto bytes = snapshot.value().view();
      CHECK_STEP(!bytes.empty() && d.import_driver_cache(bytes).ok());
      if (peer.pipeline_limits().driver_cache) {
        // 两次适配器选择可能落在不同物理设备上。
        auto merged = peer.import_driver_cache(bytes);
        CHECK_STEP(merged.ok() ||
                   merged.error().code() == caors::make_error_code(caors::errc::invalid_argument));
        if (merged.ok())
          std::puts("driver-cache-peer-ok");
      }
      std::puts("driver-cache-ok");
    } else {
      auto unavailable = d.export_driver_cache();
      CHECK_STEP(unavailable.failed() &&
                 unavailable.error().code() == caors::make_error_code(caors::errc::unsupported));
      std::puts("driver-cache-unavailable");
    }
    auto stale_kernel = extra_kernel.ref();
    auto stale_graphics = extra_graphics.ref();
    CHECK_STEP(stale_kernel != kernel.ref() && stale_graphics != graphics.ref());
    extra_kernel.reset();
    extra_graphics.reset();
    CHECK_STEP(!d.contains(stale_kernel) && !d.contains(stale_graphics));
    CHECK_STEP(d.contains(kernel.ref()) && !peer.contains(kernel.ref()));
    CHECK_STEP(d.contains(graphics.ref()) && !peer.contains(graphics.ref()));
    auto q = d.default_queue();
    auto target = targets[0].ref();
    auto bad = peer.create_command_encoder().value();
    CHECK_STEP(bad.begin_render_pass(target).failed());
    auto incomplete = d.create_command_encoder().value();
    CHECK_STEP(incomplete.begin_render_pass(target).ok());
    CHECK_STEP(std::move(incomplete).finish().failed());
    auto capabilities = d.profiling_capabilities();
    auto started = d.start_profiling();
    if (capabilities.render && capabilities.compute) {
      CHECK_STEP(started.ok());
      capture = started.value();
      CHECK_STEP(d.start_profiling().failed());
      CHECK_STEP(!peer.stop_profiling(*capture));
    } else {
      CHECK_STEP(started.failed());
      std::puts("gpu-timestamps-unsupported");
    }
    auto render = [&](gpu::texture_view_ref view, gpu::attachment_load load) {
      auto encoder = d.create_command_encoder().value();
      CHECK_STEP(encoder.draw(graphics.ref(), 3).failed());
      auto i = view == target ? 0 : 1;
      CHECK_STEP(encoder.begin_render_pass(view, load, sampling[1 - i].ref()).failed());
      {
        GRANIT_GPU_SCOPE(encoder, "draw group");
        CHECK_STEP(encoder.insert_debug_marker("prepare").ok());
        // 第二组也必须排除附件别名。合法时两组复用同一视图，只转换一次。
        gpu::bind_group_ref groups[] = {sampling[i].ref(), sampling[1 - i].ref()};
        CHECK_STEP(encoder.begin_render_pass(view, load, groups).failed());
        groups[1] = sampling[i].ref();
        CHECK_STEP(encoder.begin_render_pass(view, load, groups).ok());
        CHECK_STEP(encoder.insert_debug_marker("draw").ok());
        CHECK_STEP(encoder.begin_compute_pass().failed());
        CHECK_STEP(encoder.clear_buffer(storage.ref(), 0, 16).failed());
        CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1).failed());
        CHECK_STEP(encoder.draw(mismatch.ref(), 3, tint_offset).failed());
        CHECK_STEP(encoder.draw(graphics.ref(), 3).failed());
        CHECK_STEP(encoder.draw(graphics.ref(), 3, tint_offset).failed());
        std::uint32_t offsets[]{0, tint_offset[0] * 2};
        CHECK_STEP(encoder.draw(graphics.ref(), 3, offsets).failed());
        offsets[1] = 0;
        offsets[0] = tint_offset[0] * 2;
        CHECK_STEP(encoder.draw(graphics.ref(), 3, offsets).failed());
        offsets[0] = 0;
        CHECK_STEP(encoder.draw(graphics.ref(), 3, offsets).ok());
        offsets[0] = tint_offset[0];
        CHECK_STEP(encoder.draw(graphics.ref(), 3, offsets).ok());
        offsets[0] = 0;
        CHECK_STEP(encoder.end_pass().ok());
        CHECK_STEP(encoder.end_pass().failed());
      }
      CHECK_STEP(encoder.draw(graphics.ref(), 3).failed());
      CHECK_STEP(encoder.read_texture(view).ok());
      CHECK_STEP(encoder.read_texture(view).failed());
      return std::move(encoder).finish().value();
    };
    auto read = render(target, gpu::attachment_load::load);
    auto init = d.create_command_encoder().value();
    const float red[]{1, 0, 0, 1};
    CHECK_STEP(init.upload_buffer(tint.ref(), tint_offset[0], std::as_bytes(std::span(red))).ok());
    auto fill = d.create_command_encoder().value();
    const float blue[]{0, 0, 1, 1};
    CHECK_STEP(fill.upload_buffer(tint.ref(), 0, std::as_bytes(std::span(blue))).ok());
    auto first_slice = std::move(fill).finish().value();
    tint.reset();
    CHECK_STEP(init.begin_render_pass(targets[1].ref()).ok());
    CHECK_STEP(init.draw(graphics.ref(), 3).failed());
    CHECK_STEP(init.end_pass().ok());
    auto unrelated = std::move(init).finish().value();
    auto sample = render(targets[1].ref(), gpu::attachment_load::clear);
    auto write = render(target, gpu::attachment_load::clear);
    if (format == gpu::texture_format::rgba8_unorm)
      sampling[0].reset();
    sampling[1].reset();
    targets[0].reset();
    targets[1].reset();
    if (format == gpu::texture_format::rgba8_unorm)
      graphics.reset();
    CHECK_STEP(q.submit(write).issue == gpu::submit_issue::uninitialized_read);
    CHECK_STEP(q.submit(unrelated).status == gpu::submit_status::accepted);
    // 第二次绘制已可读，第一次仍缺少基址处的蓝色常量。补写后重试同一命令。
    CHECK_STEP(q.submit(write).issue == gpu::submit_issue::uninitialized_read && !write.empty());
    CHECK_STEP(q.submit(first_slice).status == gpu::submit_status::accepted);
    CHECK_STEP(q.submit(read).issue == gpu::submit_issue::uninitialized_read && !read.empty());
    CHECK_STEP(q.submit(write).status == gpu::submit_status::accepted);
    pixels = q.submit(read).download;
    sampled = q.submit(sample).download;
    CHECK_STEP(sampled);
    CHECK_STEP(pixels && !pixels->status());
    auto encoder = d.create_command_encoder().value();
    CHECK_STEP(encoder.begin_compute_pass().ok());
    CHECK_STEP(encoder.insert_debug_marker("dispatch").ok());
    CHECK_STEP(encoder.begin_compute_pass().failed());
    auto caps = d.pipeline_limits();
    CHECK_STEP(caps.graphics && caps.max_bind_groups >= 4 && caps.dynamic_offsets);
    CHECK_STEP(encoder.dispatch(kernel.ref(), 1).failed());
    CHECK_STEP(encoder.dispatch(empty_kernel.ref(), binding.ref(), 1).failed());
    for (unsigned i = 0; i < 3; ++i) {
      CHECK_STEP(caps.max_workgroups[i] > 0);
      if (caps.max_workgroups[i] == UINT32_MAX)
        continue;
      unsigned counts[] = {1, 1, 1};
      counts[i] = caps.max_workgroups[i] + 1;
      CHECK_STEP(encoder.dispatch(empty_kernel.ref(), counts[0], counts[1], counts[2]).failed());
    }
    CHECK_STEP(encoder.dispatch(empty_kernel.ref(), 1).ok());
    empty_kernel.reset();
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1).failed());
    std::uint32_t offsets[]{0, storage_offset};
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1, 1, 1, offsets).failed());
    offsets[1] = 0;
    if (d.binding_limits().storage_offset_alignment > 1) {
      offsets[0] = 1;
      CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1, 1, 1, offsets).failed());
    }
    offsets[0] = storage_offset;
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1, 1, 1, offsets).ok());
    offsets[0] = 0;
    CHECK_STEP(encoder.end_pass().ok());
    CHECK_STEP(encoder.dispatch(kernel.ref(), binding.ref(), 1).failed());
    CHECK_STEP(encoder.read_buffer(storage.ref(), 2, 16).failed());
    CHECK_STEP(encoder.read_buffer(storage.ref(), storage_offset, 48).ok());
    auto dispatch = std::move(encoder).finish().value();
    binding.reset();
    kernel.reset();
    auto initialize = [&](unsigned base) {
      auto c = d.create_command_encoder().value();
      std::uint32_t input[]{7 + base / 4, 8 + base / 4};
      auto bytes = std::as_bytes(std::span(input));
      CHECK_STEP(c.upload_buffer(storage.ref(), storage_offset + base, bytes.first(7)).failed());
      if (base)
        CHECK_STEP(c.upload_buffer(storage.ref(), storage_offset + base,
                                   caors::shared_byte_buffer::copy(bytes))
                       .ok());
      else
        CHECK_STEP(c.upload_buffer(storage.ref(), storage_offset + base, bytes).ok());
      std::memset(input, 0, sizeof input);
      auto cmd = std::move(c).finish().value();
      CHECK_STEP(q.submit(cmd).status == gpu::submit_status::accepted);
    };
    // 前两个向量属于绑定，第三个向量紧邻范围末尾，用于检测越界写入。
    for (unsigned base = 40; base > 0; base -= 8)
      initialize(base);
    CHECK_STEP(q.submit(dispatch).issue == gpu::submit_issue::uninitialized_read);
    initialize(0);
    storage.reset();
    if (capture) {
      CHECK_STEP(d.stop_profiling(*capture));
      auto next = d.start_profiling();
      CHECK_STEP(next.ok() && !d.stop_profiling(*capture) && d.capturing());
      CHECK_STEP(d.stop_profiling(next.value()));
    }
    values = q.submit(dispatch).download;
    CHECK_STEP(values && !values->status());
    return true;
  }
};
// 同一宿主跨事件完成纹理上传、复制和回读，所有状态只推进一次。
struct transfer_case {
  unsigned step{};
  gpu::texture_request creating;
  gpu::texture image;
  gpu::texture_view_request viewing, base_request, last_request, untouched_request;
  gpu::texture_view view, base, last, untouched;
  std::optional<gpu::readback> base_pixels, last_pixels;
  std::optional<gpu::readback_data> saved;
  static gpu::command_buffer read_level(gpu::device& d, gpu::texture_view& level) {
    auto encoder = d.create_command_encoder().value();
    CHECK_STEP(encoder.read_texture(level.ref()).ok());
    return std::move(encoder).finish().value();
  }
  gpu::buffer_request source_request, target_request;
  gpu::buffer src, dst;
  gpu::request<gpu::mapping_lease> mapping;
  std::optional<gpu::submission> copied;
  std::optional<gpu::readback> pixels;
  void upload(gpu::device& d) {
    auto batch = d.create_upload_batch().value();
    std::array<std::byte, 32> data{};
    for (unsigned i = 0; i < data.size(); ++i)
      data[i] = std::byte(i);
    gpu::texture_region region{1, 1, 0, 0, 3, 2};
    auto before = batch.remaining();
    CHECK_STEP(batch.upload_texture(image.ref(), {3, 1, 0, 0, 1, 1}, {}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), {2, 2, 0, 0, 1, 1}, {}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), {2, 1, 1, 0, 1, 1}, {}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), region, {0, 11}, data).failed());
    CHECK_STEP(batch.upload_texture(image.ref(), region, {0, UINT64_MAX}, data).failed());
    CHECK_STEP(
        batch.upload_texture(image.ref(), region, {4, 16}, std::span(data).first(31)).failed());
    CHECK_STEP(batch.remaining().bytes == before.bytes &&
               batch.remaining().operations == before.operations);
    std::array<std::byte, 96> full{};
    for (unsigned i = 0; i < full.size(); ++i)
      full[i] = std::byte(i + 31);
    CHECK_STEP(batch.upload_texture(image.ref(), {0, 1, 0, 0, 6, 4}, {}, full).ok());
    CHECK_STEP(batch.upload_texture(image.ref(), region, {4, 16}, data).ok());
    CHECK_STEP(batch.upload_texture(image.ref(), {2, 1, 0, 0, 1, 1}, {8, 0}, data).ok());
    std::array<std::byte, 4> patch{std::byte{250}, std::byte{251}, std::byte{252}, std::byte{253}};
    CHECK_STEP(batch
                   .upload_texture(image.ref(), {1, 1, 2, 1, 1, 1}, {},
                                   caors::shared_byte_buffer::copy(patch))
                   .ok());
    CHECK_STEP(batch.remaining().bytes == before.bytes - 128 &&
               batch.remaining().operations == before.operations - 4);
    data.fill(std::byte{});
    full.fill(std::byte{});
    auto q = d.default_queue();
    auto read = read_level(d, view);
    auto early = q.submit(read);
    CHECK_STEP(early.status == gpu::submit_status::rejected_reusable &&
               early.issue == gpu::submit_issue::uninitialized_read && !read.empty());
    auto cmd = std::move(batch).finish().value();
    CHECK_STEP(q.submit(cmd).status == gpu::submit_status::accepted);
    auto partial = d.create_upload_batch().value();
    CHECK_STEP(partial.upload_texture(image.ref(), {1, 0, 0, 0, 1, 2}, {}, data).ok());
    CHECK_STEP(partial.upload_texture(image.ref(), {1, 0, 1, 0, 2, 2}, {}, data).ok());
    auto split = std::move(partial).finish().value();
    CHECK_STEP(q.submit(split).issue == gpu::submit_issue::uninitialized_read && !split.empty());
    auto other = read_level(d, untouched);
    CHECK_STEP(q.submit(other).issue == gpu::submit_issue::uninitialized_read);
    pixels = q.submit(read).download;
    auto first = read_level(d, base);
    auto tail = read_level(d, last);
    base_pixels = q.submit(first).download;
    last_pixels = q.submit(tail).download;
    CHECK_STEP(pixels && base_pixels && last_pixels);
    auto abandoned = read_level(d, base);
    auto receipt = q.submit(abandoned);
    CHECK_STEP(receipt.download && !receipt.download->status());
    receipt.download.reset();
  }
  bool run(gpu::device& d, gpu::texture_format format) {
    if (step == 0) {
      creating = d.request_texture({6, 4, 2, 3, format,
                                    gpu::texture_usage::sampled | gpu::texture_usage::copy_dst |
                                        gpu::texture_usage::copy_src});
      source_request =
          d.request_buffer({64, gpu::buffer_usage::copy_src, gpu::memory_intent::upload, true});
#ifndef __EMSCRIPTEN__
      target_request =
          d.request_buffer({64, gpu::buffer_usage::copy_dst, gpu::memory_intent::readback, true});
#endif
    } else if (step == 1) {
      if (!collect(creating, image))
        return false;
#ifdef __EMSCRIPTEN__
      auto unsupported = source_request.try_take();
      if (!unsupported)
        return false;
      CHECK_STEP(unsupported->failed() && unsupported->error().reason.code() ==
                                              caors::make_error_code(caors::errc::unsupported));
#else
      if (!collect(source_request, src) || !collect(target_request, dst))
        return false;
      CHECK_STEP(d.query_access(src.ref()).value().direct == gpu::map_access::write);
      CHECK_STEP(d.query_access(dst.ref()).value().direct == gpu::map_access::read);
      mapping = d.request_mapping(src.ref(), gpu::map_access::write, 8, 16);
#endif
      viewing = d.request_texture_view(image.ref(), {1, 1, 1, 1});
      base_request = d.request_texture_view(image.ref(), {0, 1, 1, 1});
      last_request = d.request_texture_view(image.ref(), {2, 1, 1, 1});
      untouched_request = d.request_texture_view(image.ref(), {1, 1, 0, 1});
    } else if (step == 2) {
      if (!collect(viewing, view) || !collect(base_request, base) || !collect(last_request, last) ||
          !collect(untouched_request, untouched))
        return false;
#ifndef __EMSCRIPTEN__
      auto ready = mapping.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto lease = std::move(*ready).value();
      auto bytes = lease.write().value();
      CHECK_STEP(bytes.size() == 16 && lease.read().failed());
      for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = std::byte(i + 9);
      CHECK_STEP(std::move(lease).commit().ok());
      auto encoder = d.create_command_encoder().value();
      CHECK_STEP(encoder.copy_buffer(src.ref(), 8, dst.ref(), 16, 16).ok());
      auto cmd = std::move(encoder).finish().value();
      copied = d.default_queue().submit(cmd).observer;
      CHECK_STEP(copied);
      auto conflict = d.request_mapping(dst.ref(), gpu::map_access::read, 16, 16).try_take();
      CHECK_STEP(conflict && conflict->failed() &&
                 conflict->error().reason.code() == caors::make_error_code(caors::errc::pending));
#endif
      upload(d);
    } else if (step == 3) {
      auto result = pixels->status();
      auto first = base_pixels->status();
      auto tail = last_pixels->status();
      if (!result || !first || !tail)
        return false;
      CHECK_STEP(result->ok() && first->ok() && tail->ok());
      auto& top = first->value();
      CHECK_STEP(top.width == 6 && top.height == 4 && top.bytes.view().size() == 96);
      for (unsigned i = 0; i < 96; ++i)
        CHECK_STEP(top.bytes.view()[i] == std::byte(i + 31));
      saved = tail->value();
      CHECK_STEP(saved->width == 1 && saved->height == 1 && saved->bytes.view().size() == 4);
      auto bytes = result->value().bytes.view();
      CHECK_STEP(result->value().width == 3 && result->value().height == 2 && bytes.size() == 24);
      for (unsigned i = 0; i < 24; ++i)
        CHECK_STEP(bytes[i] == std::byte(i < 12 ? i + 4 : i < 20 ? i + 8 : i + 230));
#ifndef __EMSCRIPTEN__
      if (!copied->status())
        return false;
      CHECK_STEP(copied->status()->ok());
      mapping = d.request_mapping(dst.ref(), gpu::map_access::read, 16, 16);
#endif
    } else if (step == 4) {
      pixels.reset();
      base_pixels.reset();
      last_pixels.reset();
#ifndef __EMSCRIPTEN__
      auto result = mapping.try_take();
      if (!result)
        return false;
      CHECK_STEP(result->ok());
      auto lease = std::move(*result).value();
      auto bytes = lease.read().value();
      CHECK_STEP(bytes.size() == 16 && lease.write().failed());
      for (unsigned i = 0; i < 16; ++i)
        CHECK_STEP(bytes[i] == std::byte(i + 9));
#endif
    } else
      return true;
    ++step;
    return false;
  }
};
struct recording_case {
  std::optional<gpu::frame_context> frames;
  gpu::buffer_request a, b, limited, large_request, over_budget;
  gpu::buffer large;
  std::optional<gpu::readback> tail;
  static constexpr std::size_t large_size = 68 * 1024;
  gpu::buffer restricted;
  gpu::buffer src, dst;
  gpu::command_buffer held;
  std::optional<gpu::submission> completed;
  void start(gpu::device& d, gpu::device& peer) {
    gpu::buffer_desc desc{256, gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst};
    limited = peer.request_buffer(desc);
    over_budget = peer.request_buffer({2 * 1024 * 1024, desc.usage});
    large_request = d.request_buffer({large_size, desc.usage});
    desc.memory = gpu::memory_intent::upload;
    a = d.request_buffer(desc);
    desc.memory = gpu::memory_intent::device;
    b = d.request_buffer(desc);
  }
  bool run(gpu::device& d, gpu::device& peer) {
    if (!collect(a, src) || !collect(b, dst) || !collect(limited, restricted))
      return false;
    if (!collect(large_request, large))
      return false;
    auto denied = over_budget.try_take();
    if (!denied)
      return false;
    CHECK_STEP(denied->failed() && denied->error().issue == gpu::request_issue::budget_limit);
    CHECK_STEP(denied->error().required > denied->error().available);
    CHECK_STEP(peer.effective_budget().value().staging == 0);
    auto limited_encoder = peer.create_command_encoder().value();
    std::byte tiny[4]{};
    auto blocked = limited_encoder.upload_buffer(restricted.ref(), 0, tiny);
    CHECK_STEP(blocked.failed() &&
               blocked.error().code() == caors::make_error_code(caors::errc::out_of_memory));
    CHECK_STEP(limited_encoder.read_buffer(restricted.ref(), 0, 4).failed());
    CHECK_STEP(limited_encoder.clear_buffer(restricted.ref(), 0, 4).ok());
    auto clear = std::move(limited_encoder).finish().value();
    CHECK_STEP(peer.default_queue().submit(clear).status == gpu::submit_status::accepted);
    auto refused = peer.create_upload_batch().value();
    CHECK_STEP(refused.upload_buffer(restricted.ref(), 0, tiny).error().issue ==
               gpu::transfer_issue::budget_limit);
    auto big = d.create_upload_batch().value();
    static std::array<std::byte, large_size> payload{};
    payload.back() = std::byte{73};
    CHECK_STEP(big.upload_buffer(large.ref(), 0, payload).ok());
    payload.back() = std::byte{};
    auto upload = std::move(big).finish().value();
    CHECK_STEP(d.default_queue().submit(upload).status == gpu::submit_status::accepted);
    auto check = d.create_command_encoder().value();
    CHECK_STEP(check.read_buffer(large.ref(), large_size - 4, 4).ok());
    auto big_cmd = std::move(check).finish().value();
    tail = d.default_queue().submit(big_cmd).download;
    CHECK_STEP(tail && d.memory_usage().value().staging.in_flight >= large_size);
    large.reset();
    auto from = src.ref(), to = dst.ref();
    rg::builder builder;
    auto input = builder.import_buffer("input", 128, gpu::buffer_usage::copy_src).value();
    auto output = builder.import_buffer("output", 256, gpu::buffer_usage::copy_dst).value();
    auto copy = builder.add_pass("copy").value();
    CHECK_STEP(builder.read(copy, input.initial()).ok());
    auto written = builder.write(copy, output.initial(), rg::write_mode::discard);
    CHECK_STEP(written.ok());
    struct copy_data {
      rg::version source, target;
    };
    CHECK_STEP(builder
                   .record(copy, copy_data{input.initial(), written.value()},
                           [](const copy_data& data, rg::recorder& r) {
                             r.copy_buffer(data.source, {0, 128}, data.target, 0);
                           })
                   .ok());
    CHECK_STEP(builder.output(written.value()).ok());
    auto graph = std::move(builder).finish().value();
    auto plan = graph.compile().value();
    CHECK_STEP(plan.order().size() == 1 && plan.order().front() == "copy");
    CHECK_STEP(plan.validate_recording().ok());
    rg::binding imports[] = {{output, to}, {input, from}};
    CHECK_STEP(graph.validate_imports(d, imports).ok());
    CHECK_STEP(graph.validate_imports(peer, imports).error() == rg::issue::expired_resource);
    CHECK_STEP(graph.validate_imports(d, {}).error() == rg::issue::missing_binding);
    imports[0] = {input, to};
    CHECK_STEP(graph.validate_imports(d, imports).error() == rg::issue::duplicate_binding);
    imports[0] = {output, from};
    CHECK_STEP(graph.validate_imports(d, imports).error() == rg::issue::alias);
    imports[1] = {input, to};
    CHECK_STEP(graph.validate_imports(d, imports).ok());
    rg::builder other;
    auto bigger = other.import_buffer("input", 257, gpu::buffer_usage::copy_src).value();
    CHECK_STEP(other.read(other.add_pass("read").value(), bigger.initial()).ok());
    rg::binding too_small[] = {{bigger, from}};
    CHECK_STEP(graph.validate_imports(d, too_small).error() == rg::issue::invalid_resource);
    auto larger_graph = std::move(other).finish().value();
    CHECK_STEP(larger_graph.validate_imports(d, too_small).error() ==
               rg::issue::incompatible_resource);
    auto access = d.query_access(from).value();
    CHECK_STEP(access.direct == gpu::map_access::none && access.copy_src && access.copy_dst);
    CHECK_STEP(peer.query_access(from).failed());
    auto wrong = peer.create_command_encoder().value();
    CHECK_STEP(wrong.clear_buffer(from, 0, 4).failed());
    CHECK_STEP(std::move(wrong).finish().failed());
    frames.emplace(d.create_frame_context({1}).value());
    auto lease = frames->try_begin().value();
    auto left = lease.create_command_encoder().value();
    auto right = lease.create_command_encoder().value();
    lease.end();
    CHECK_STEP(lease.create_command_encoder().failed());
    CHECK_STEP(frames->try_begin().error().issue == gpu::frame_issue::busy);
    gpu::command_buffer first, second;
    auto record = [from, to](gpu::command_encoder encoder, gpu::command_buffer& output) {
      CHECK_STEP(encoder.copy_buffer(from, 0, to, 0, 0).failed());
      CHECK_STEP(encoder.clear_buffer(from, 2, 16).failed());
      CHECK_STEP(encoder.clear_buffer(from, 252, 8).failed());
      std::byte bytes[16]{};
      CHECK_STEP(encoder.upload_buffer(from, 64, bytes).ok());
      CHECK_STEP(encoder.clear_buffer(from, 0, 64).ok());
      CHECK_STEP(encoder.copy_buffer(from, 0, from, 0, 16).failed());
      CHECK_STEP(encoder.copy_buffer(from, 196, to, 0, 64).failed());
      CHECK_STEP(encoder.copy_buffer(from, 0, to, 0, 64).ok());
      output = std::move(encoder).finish().value();
      CHECK_STEP(std::move(encoder).finish().failed());
    };
#ifndef __EMSCRIPTEN__
    std::thread worker([&] { record(std::move(left), first); });
    record(std::move(right), second);
    worker.join();
#else
    record(std::move(left), first);
    record(std::move(right), second);
#endif
    auto late = d.create_command_encoder().value();
    CHECK_STEP(late.copy_buffer(from, 0, to, 0, 64).ok());
    auto retry = std::move(late).finish().value();
    auto pending = d.create_command_encoder().value();
    CHECK_STEP(pending.clear_buffer(from, 0, 4).ok());
    src.reset();
    CHECK_STEP(graph.validate_imports(d, imports).error() == rg::issue::expired_resource);
    dst.reset();
    CHECK_STEP(pending.clear_buffer(from, 0, 4).failed());
    held = std::move(pending).finish().value();
    CHECK_STEP(frames->try_begin().error().issue == gpu::frame_issue::busy);
    auto rejected = peer.default_queue().submit(second);
    CHECK_STEP(rejected.status == gpu::submit_status::rejected_reusable && !second.empty());
    CHECK_STEP(rejected.issue == gpu::submit_issue::wrong_queue && rejected.reason.failed());
    auto q = d.default_queue();
    CHECK_STEP(q.submit(retry).issue == gpu::submit_issue::uninitialized_read && !retry.empty());
    auto success = q.submit(second);
    CHECK_STEP(success.status == gpu::submit_status::accepted && second.empty());
    CHECK_STEP(success.issue == gpu::submit_issue::none && success.reason.ok());
    auto empty = q.submit(second);
    CHECK_STEP(empty.status == gpu::submit_status::rejected_consumed &&
               empty.issue == gpu::submit_issue::empty_command);
    CHECK_STEP(q.submit(retry).status == gpu::submit_status::accepted);
    auto receipt = q.submit(first);
    CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.observer && first.empty());
    auto stats = d.memory_usage().value();
    CHECK_STEP(stats.staging.logical >= 32 && stats.staging.in_flight > 0);
    CHECK_STEP(stats.resources.in_flight >= 512 && !stats.resources.actual_physical);
    completed = receipt.observer;
    return true;
  }
};
struct window_pair {
  std::optional<gpu::surface> left, right;
#ifdef GPU_TEST_SDL3
  SDL_Window* windows[2]{};
#elif defined(_WIN32)
  HWND windows[2]{};
#elif defined(GPU_TEST_XCB)
  std::unique_ptr<xcb_connection_t, decltype(&xcb_disconnect)> connection{nullptr, xcb_disconnect};
  xcb_window_t windows[2]{};

  void checked(xcb_void_cookie_t cookie) {
    auto* error = xcb_request_check(connection.get(), cookie);
    if (error) {
      std::fprintf(stderr, "XCB request %u failed: %u\n", error->major_code, error->error_code);
      std::free(error);
      CHECK_STEP(false);
    }
    CHECK_STEP(!xcb_connection_has_error(connection.get()));
  }

  void destroy_window(unsigned index) {
    checked(xcb_destroy_window_checked(connection.get(), windows[index]));
    windows[index] = XCB_NONE;
  }
#endif
  void create(gpu::instance& root) {
#ifdef _WIN32
#ifdef GPU_TEST_SDL3
    for (auto& handle : windows) {
      handle = SDL_CreateWindow("Granit", 160, 120, SDL_WINDOW_HIDDEN);
      CHECK_STEP(handle);
    }
    CHECK_STEP(sdl::create_surface(root, nullptr).failed());
    auto offscreen = gpu::create_instance().value();
    CHECK_STEP(sdl::create_surface(offscreen, windows[0]).failed());
    offscreen.request_close();
    auto a = sdl::create_surface(root, windows[0]);
    auto b = sdl::create_surface(root, windows[1]);
#else
    auto module = GetModuleHandleW(nullptr);
    CHECK_STEP(root.create_surface(gpu::from_win32(module, nullptr)).failed());
    for (auto& handle : windows) {
      handle = CreateWindowExW(0, L"STATIC", L"Granit", WS_OVERLAPPEDWINDOW, 0, 0, 160, 120,
                               nullptr, nullptr, module, nullptr);
      CHECK_STEP(handle);
    }
    auto a = root.create_surface(gpu::from_win32(module, windows[0]));
    auto b = root.create_surface(gpu::from_win32(module, windows[1]));
#endif
#elif defined(GPU_TEST_XCB)
    int screen{};
    connection.reset(xcb_connect(nullptr, &screen));
    auto* host = connection.get();
    CHECK_STEP(host && !xcb_connection_has_error(host));
    auto it = xcb_setup_roots_iterator(xcb_get_setup(host));
    for (int i = 0; i < screen && it.rem; ++i)
      xcb_screen_next(&it);
    CHECK_STEP(it.rem && it.data);
    const auto& display = *it.data;
    CHECK_STEP(root.create_surface(gpu::from_xcb(host, XCB_NONE)).failed());
    for (auto& handle : windows) {
      handle = xcb_generate_id(host);
      checked(xcb_create_window_checked(host, XCB_COPY_FROM_PARENT, handle, display.root, 0, 0, 160,
                                        120, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT, display.root_visual,
                                        0, nullptr));
      checked(xcb_map_window_checked(host, handle));
    }
    CHECK_STEP(root.create_surface(gpu::from_xcb(nullptr, windows[0])).failed());
    auto a = root.create_surface(gpu::from_xcb(host, windows[0]));
    auto b = root.create_surface(gpu::from_xcb(host, windows[1]));
#elif defined(__EMSCRIPTEN__)
    CHECK_STEP(root.create_surface(gpu::from_canvas("#missing")).failed());
    CHECK_STEP(root.create_surface(gpu::from_canvas("[")).failed());
    auto a = root.create_surface(gpu::from_canvas("#left"));
    auto b = root.create_surface(gpu::from_canvas("#right"));
#else
    (void)root;
#endif
#if defined(_WIN32) || defined(__EMSCRIPTEN__) || defined(GPU_TEST_XCB)
    CHECK_STEP(a.ok() && b.ok());
    left.emplace(std::move(a).value());
    right.emplace(std::move(b).value());
#endif
  }
  template <class T> void check(T& owner) {
    if (!left)
      return;
    for (auto ref : {left->ref(), right->ref()}) {
      auto caps = owner.query_surface(ref);
      CHECK_STEP(caps.ok() && !caps.value().formats().empty());
      CHECK_STEP(caps.value().modes().front() == gpu::present_mode::fifo);
    }
  }
  gpu::swapchain_request opening, left_opening;
  std::optional<gpu::swapchain> left_chain;
  bool pausing{}, detached{};
  std::optional<gpu::swapchain> chain;
  gpu::swapchain_desc config{};
  unsigned pass{}, presented{};
  bool cancelled{};
  std::optional<gpu::completion_point> previous;
  std::optional<gpu::acquired_image> expired;
  std::optional<gpu::command_buffer> stale;
  bool tested_expiry{};
  bool configure(gpu::device& owner, gpu::device& peer) {
    if (!right)
      return true;
    if (pass == 4)
      return true;
    if (expired) {
      CHECK_STEP(expired->empty());
      auto refused = owner.default_queue().submit(*stale);
      CHECK_STEP(refused.issue == gpu::submit_issue::expired_image && stale->empty());
      expired.reset();
      stale.reset();
    }
    if (pass == 0) {
      auto caps = owner.query_surface(right->ref());
      CHECK_STEP(caps.ok());
      config = caps.value().recommend({160, 120}).value();
      auto left_config = owner.query_surface(left->ref()).value().recommend({160, 120}).value();
      left_opening = owner.request_swapchain(left->ref(), left_config);
      opening = owner.request_swapchain(right->ref(), config);
      auto rejected = peer.request_swapchain(right->ref(), config).try_take();
      CHECK_STEP(rejected && rejected->failed());
      ++pass;
      return false;
    }
    if (!left_chain) {
      auto value = left_opening.try_take();
      if (!value)
        return false;
      CHECK_STEP(value->ok());
      left_chain.emplace(std::move(*value).value());
    }
    if (!chain) {
      auto value = opening.try_take();
      if (!value)
        return false;
      CHECK_STEP(value->ok());
      chain.emplace(std::move(*value).value());
    }
    if (!pausing) {
      auto got = left_chain->try_acquire();
      if (got.failed()) {
        CHECK_STEP(got.error().issue == gpu::acquire_issue::not_ready);
        return false;
      }
      auto image = std::move(got).value();
      auto encoder = owner.create_command_encoder("Pair encoder").value();
      {
        GRANIT_GPU_SCOPE(encoder, "Pair group");
        CHECK_STEP(
            encoder
                .begin_render_pass(image.view(), gpu::attachment_load::clear, {}, {}, "Pair clear")
                .ok());
        GRANIT_GPU_MARKER(encoder, "Pair marker");
        CHECK_STEP(encoder.end_pass().ok());
      }
      auto cmd = std::move(encoder).finish("Pair commands").value();
      auto submitted = owner.default_queue().submit(cmd);
      CHECK_STEP(submitted.observer);
      CHECK_STEP(left_chain->present(image, submitted.observer->point()).error.ok());
      auto pause = config;
      pause.pixels = {};
      CHECK_STEP(left_chain->request_reconfigure(pause).ok());
      pausing = true;
      return false;
    }
    if (!detached) {
      if (left_chain->state() == gpu::target_state::reconfiguring)
        return false;
      CHECK_STEP(left_chain->try_acquire().error().issue == gpu::acquire_issue::paused);
      // 右窗已在左窗暂停期间完成呈现，此时让左侧宿主目标退出。
      if (presented) {
#ifdef __EMSCRIPTEN__
        EM_ASM({
          const old = document.querySelector('#left');
          old.replaceWith(old.cloneNode());
        });
        CHECK_STEP(owner.query_surface(left->ref()).failed());
#endif
        left->request_close();
        CHECK_STEP(owner.query_surface(left->ref()).failed());
        CHECK_STEP(owner.query_surface(right->ref()).ok());
        detached = true;
      }
    }
    if (detached && presented == 1) {
      if (!left->close_status().drained())
        return false;
      CHECK_STEP(left_chain->close_status().drained());
#ifdef GPU_TEST_SDL3
      if (windows[0]) {
        CHECK_STEP(SDL_GetWindowID(windows[0]));
        SDL_DestroyWindow(windows[0]);
        windows[0] = nullptr;
      }
#elif defined(_WIN32)
      if (windows[0]) {
        CHECK_STEP(IsWindow(windows[0]) && DestroyWindow(windows[0]));
        windows[0] = nullptr;
      }
#elif defined(GPU_TEST_XCB)
      if (windows[0])
        destroy_window(0);
#endif
    }
    if (chain->state() == gpu::target_state::reconfiguring) {
      CHECK_STEP(chain->configuration().failed());
      return false;
    }
    if (pass == 2) {
      CHECK_STEP(chain->state() == gpu::target_state::paused && chain->configuration().failed());
      CHECK_STEP(chain->try_acquire().error().issue == gpu::acquire_issue::paused);
      config.pixels = {120, 90};
#ifdef GPU_TEST_XCB
      // 在暂停期间调整原生窗口，等服务端处理完再恢复交换链。
      const std::uint32_t size[]{config.pixels.width, config.pixels.height};
      checked(xcb_configure_window_checked(
          connection.get(), windows[1], XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size));
#endif
      CHECK_STEP(chain->request_reconfigure(config).ok());
    } else {
      CHECK_STEP(chain->state() == gpu::target_state::ready);
      auto actual = chain->configuration().value();
      CHECK_STEP(actual.color.format == config.color.format && actual.mode == config.mode);
      CHECK_STEP(actual.pixels.width && actual.pixels.height);
#ifdef GPU_TEST_XCB
      CHECK_STEP(actual.pixels.width == config.pixels.width &&
                 actual.pixels.height == config.pixels.height);
#endif
#ifdef __EMSCRIPTEN__
      CHECK_STEP(actual.pixels.width == config.pixels.width &&
                 EM_ASM_INT({ return document.querySelector('#right').width; }) ==
                     static_cast<int>(actual.pixels.width));
#endif
      auto got = chain->try_acquire();
      if (got.failed()) {
        CHECK_STEP(got.error().issue == gpu::acquire_issue::not_ready);
        return false;
      }
      auto image = std::move(got).value();
      auto ref = image.view();
      CHECK_STEP(owner.contains(ref) && !peer.contains(ref));
      CHECK_STEP(chain->try_acquire().error().issue == gpu::acquire_issue::not_ready);
      auto encoder = owner.create_command_encoder().value();
      CHECK_STEP(encoder.begin_render_pass(ref, gpu::attachment_load::load).failed());
      CHECK_STEP(
          encoder.begin_render_pass(ref, gpu::attachment_load::clear, {}, {}, "Pair second").ok());
      GRANIT_GPU_MARKER(encoder, "Second marker");
      CHECK_STEP(encoder.end_pass().ok());
      auto cmd = std::move(encoder).finish().value();
      auto q = owner.default_queue();
      if (pass == 1) {
        auto bad = config;
        bad.mode = static_cast<gpu::present_mode>(255);
        CHECK_STEP(chain->request_reconfigure(bad).failed() && chain->configuration().ok());
        auto paused = config;
        paused.pixels.width = 0;
        CHECK_STEP(chain->request_reconfigure(paused).ok());
        CHECK_STEP(chain->configuration().failed() && chain->request_reconfigure(config).failed());
        CHECK_STEP(image.empty() && !owner.contains(ref));
        auto refused = q.submit(cmd);
        CHECK_STEP(refused.issue == gpu::submit_issue::expired_image && cmd.empty());
      } else {
#ifdef __EMSCRIPTEN__
        if (!tested_expiry) {
          tested_expiry = true;
          expired.emplace(std::move(image));
          stale.emplace(std::move(cmd));
          return false;
        }
#endif
        auto receipt = q.submit(cmd);
        CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.observer);
        auto point = receipt.observer->point();
        if (!cancelled) {
          cancelled = true;
          image.cancel();
          image.cancel();
          CHECK_STEP(image.empty());
          previous = point;
          return false;
        }
        auto wrong = chain->present(image, *previous);
        CHECK_STEP(wrong.disposition == gpu::present_disposition::retained &&
                   wrong.error.failed() && !image.empty());
        auto result = chain->present(image, point);
        CHECK_STEP(result.error.ok() && image.empty() && !owner.contains(ref));
#ifdef __EMSCRIPTEN__
        CHECK_STEP(result.disposition == gpu::present_disposition::consumed);
#else
        CHECK_STEP(result.disposition == gpu::present_disposition::queued);
#endif
        CHECK_STEP(chain->present(image, point).error.failed());
        previous = point;
        if (++presented < 6) {
          if (presented == 3 || result.state == gpu::target_state::outdated)
            CHECK_STEP(chain->request_reconfigure(config).ok());
          return false;
        }
        std::puts("multi-window-ok");
        std::puts("swapchain-ok");
      }
    }
    ++pass;
    return false;
  }
  void release() {
    if (!left)
      return;
    CHECK_STEP(left_chain && left_chain->close_status().drained() && detached);
    CHECK_STEP(chain && chain->close_status().drained());
    CHECK_STEP(left->close_status().drained() && right->close_status().drained());
#ifdef GPU_TEST_SDL3
    CHECK_STEP(!windows[0] && SDL_GetWindowID(windows[1]));
    SDL_DestroyWindow(windows[1]);
    SDL_Quit();
    std::puts("sdl-borrow-ok");
#elif defined(_WIN32)
    CHECK_STEP(!windows[0] && IsWindow(windows[1]) && DestroyWindow(windows[1]));
#elif defined(GPU_TEST_XCB)
    CHECK_STEP(!windows[0] && windows[1]);
    destroy_window(1);
    connection.reset();
    std::puts("xcb-borrow-ok");
#elif defined(__EMSCRIPTEN__)
    CHECK_STEP(EM_ASM_INT({ return document.querySelector('#right').isConnected; }));
#endif
    std::puts("surface-pair-ok");
  }
};
#ifdef GPU_TEST_IMGUI
#include "../imgui/live.h"
#endif
// 每批复用同一附件，提交前释放所有公开身份。第九条命令必须等待容量再提交。
struct stress_case {
  static constexpr unsigned capacity = 8;
  unsigned batches{}, completed{}, side{};
  enum class stage { allocate, texture, view, collect, retire } state{};
  gpu::texture_request image;
  gpu::texture_view_request view;
  gpu::command_buffer retry;
  std::array<std::optional<gpu::readback>, capacity + 1> reads;
  std::uint64_t peak_resources{}, peak_readback{};
  using clock = std::chrono::steady_clock;
  clock::time_point deadline{};

  void sample(const gpu::device& device) {
    auto stats = device.memory_usage().value();
    CHECK_STEP(stats.resources.in_flight && stats.readback.in_flight);
    if (stats.resources.backing > peak_resources)
      peak_resources = stats.resources.backing;
    if (stats.readback.backing > peak_readback)
      peak_readback = stats.readback.backing;
  }

  bool tick(const gpu::device& device) {
    CHECK_STEP(device.error().ok());
    if (state != stage::allocate)
      CHECK_STEP(clock::now() < deadline);
    auto queue = device.default_queue();
    switch (state) {
    case stage::allocate:
      deadline = clock::now() + std::chrono::seconds(30);
      side = completed % 2 ? 32 : 16;
      image = device.request_texture(
          {side, side, 1, 1, gpu::texture_format::rgba8_unorm,
           gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src});
      state = stage::texture;
      break;
    case stage::texture: {
      auto result = image.try_take();
      if (!result)
        break;
      CHECK_STEP(result->ok());
      view = device.request_texture_view(result->value().ref());
      state = stage::view;
      break;
    }
    case stage::view: {
      auto result = view.try_take();
      if (!result)
        break;
      CHECK_STEP(result->ok());
      auto target = result->value().ref();
      std::array<gpu::command_buffer, capacity + 1> commands;
      for (auto& cmd : commands) {
        auto encoder = device.create_command_encoder().value();
        CHECK_STEP(encoder.begin_render_pass(target).ok());
        CHECK_STEP(encoder.end_pass().ok());
        CHECK_STEP(encoder.read_texture(target).ok());
        cmd = std::move(encoder).finish().value();
      }
      result.reset();
      CHECK_STEP(!device.contains(target));
      for (unsigned i = 0; i < capacity; ++i) {
        auto receipt = queue.submit(commands[i]);
        CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.download);
        reads[i] = receipt.download;
      }
      retry = std::move(commands.back());
      auto full = queue.submit(retry);
      CHECK_STEP(full.status == gpu::submit_status::rejected_reusable &&
                 full.issue == gpu::submit_issue::capacity && !retry.empty());
      sample(device);
      if (completed == batches) {
        // 额外一批在队列满载时放弃回读和未接纳命令，立即请求关闭。
        for (auto& read : reads)
          read.reset();
        retry.reset();
        sample(device);
        std::printf("stress-close in-flight=%u\n", capacity);
        return true;
      }
      state = stage::collect;
      break;
    }
    case stage::collect: {
      bool pending = false;
      for (auto& read : reads) {
        if (!read)
          continue;
        auto result = read->status();
        if (!result) {
          pending = true;
          continue;
        }
        CHECK_STEP(result->ok());
        auto& data = result->value();
        CHECK_STEP(data.width == side && data.height == side &&
                   data.bytes.view().size() == side * side * 4);
        for (auto byte : data.bytes.view())
          CHECK_STEP(byte == std::byte{});
        read.reset();
      }
      if (pending)
        break;
      if (!retry.empty()) {
        auto receipt = queue.submit(retry);
        if (receipt.issue == gpu::submit_issue::capacity) {
          CHECK_STEP(receipt.status == gpu::submit_status::rejected_reusable);
          break;
        }
        CHECK_STEP(receipt.status == gpu::submit_status::accepted && receipt.download &&
                   retry.empty());
        reads.back() = receipt.download;
        sample(device);
        break;
      }
      state = stage::retire;
      break;
    }
    case stage::retire: {
      auto stats = device.memory_usage().value();
      for (auto account : {stats.resources, stats.readback, stats.staging})
        if (account.backing || account.in_flight || account.logical)
          return false;
      ++completed;
      if (completed % 256 == 0) {
        std::printf("stress batches=%u submissions=%u peak_resources=%llu peak_readback=%llu\n",
                    completed, completed * (capacity + 1),
                    static_cast<unsigned long long>(peak_resources),
                    static_cast<unsigned long long>(peak_readback));
        std::fflush(stdout);
      }
      state = stage::allocate;
      break;
    }
    }
    return false;
  }
};

struct session {
#ifdef GPU_TEST_IMGUI
  imgui_case ui;
#endif
#ifdef GRANIT_TEST_RELOAD_STAGES
  std::optional<reload_case> reload;
  std::optional<gpu::device> rebuilt;
#endif
  stress_case stress;
  graph_test::scenario graph_case;
  material_test::replacement residency;
  material_test::scenario materials;
  std::optional<mask_test::scenario> mask;
  unlit_test::scenario unlit;
  gpu::buffer_request geometry_request;
  std::optional<gpu::readback> geometry_bytes;
  window_pair windows;
  recording_case recordings;
  transfer_case transfers;
  pipeline_case pipelines;
  binding_case bindings;
  gpu::shader_module_request valid_module;
  gpu::shader_module_request invalid_module;
  bool saw_invalid{};
  int loss_order{};
  gpu::instance root;
  gpu::device_request opening;
  gpu::adapter_request selecting;
  std::optional<gpu::device> first;
  std::optional<gpu::device> second;
  gpu::queue borrowed;
  bool inject_buffer{};
  gpu::buffer_request invalid_native;
  gpu::buffer_request allocating;
  gpu::buffer survivor;
  gpu::sampler_request sampler_request;
  gpu::texture_request image_request;
  gpu::texture_view_request view_request;
  gpu::texture_view_request full_request;
  static constexpr gpu::buffer_desc desc{256,
                                         gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst};
  enum class phase {
    initial,
    stressing,
    selecting,
    creating,
    buffers,
    image,
    views,
    sampling,
    modules,
    layouts,
    groups,
    prepare,
    create,
    pipelines,
    recording,
    completion,
    graph_execution,
    geometry,
    materials,
    coverage,
    display,
    returning,
    local_close,
#ifdef GRANIT_TEST_RELOAD_STAGES
    updating,
    reopening,
    rebuilding,
#endif
    loss,
    closing
  } step = phase::initial;

  explicit session(gpu::instance instance, bool live, unsigned batches = 0)
      : root(std::move(instance)) {
    if (batches) {
      stress.batches = batches;
      gpu::device_desc desc{};
      desc.submission_capacity = stress_case::capacity;
      opening = root.request_device(desc);
      return;
    }
    auto cancelled = root.request_device();
    CHECK_STEP(!cancelled.try_take());
    cancelled.cancel();
    cancelled.cancel();
    auto result = cancelled.try_take();
    CHECK_STEP(result && result->failed());
    CHECK_STEP(result->error().reason.code() == caors::make_error_code(caors::errc::cancelled));
    auto repeated = cancelled.try_take();
    CHECK_STEP(repeated && repeated->failed());
    CHECK_STEP(repeated->error().issue == gpu::request_issue::already_taken);
    auto empty = gpu::device_request{}.try_take();
    CHECK_STEP(empty && empty->failed() && empty->error().issue == gpu::request_issue::empty);
    CHECK_STEP(!root.close_status().drained());
    if (!live) {
      opening = root.request_device();
      stop();
      auto stopped = opening.try_take();
      CHECK_STEP(stopped && stopped->failed());
      return;
    }
    opening = root.request_device();
  }

#ifdef __EMSCRIPTEN__
  std::optional<gpu::surface> incompatible;
  gpu::adapter_request incompatible_request;
#endif
  void open_windows() {
    windows.create(root);
    gpu::surface_ref refs[] = {windows.left->ref(), windows.right->ref()};
    gpu::device_desc desc{.required_surfaces = refs};
#ifdef __EMSCRIPTEN__
    desc.request_timestamps = !EM_ASM_INT({ return location.search.includes("no-timestamps"); });
#endif
    opening = root.request_device(desc);
#ifdef __EMSCRIPTEN__
    incompatible.emplace(root.create_surface(gpu::from_canvas("#occupied")).value());
    refs[1] = incompatible->ref();
    incompatible_request = root.request_adapter({.required_surfaces = refs});
#endif
  }
  bool startup{};
  bool external_event{};
#ifdef __EMSCRIPTEN__
  bool holding_window{};
#endif
  void exit_during_startup() {
    startup = true;
    root.poll();
    CHECK_STEP(!opening.try_take());
    stop();
    auto cancelled = opening.try_take();
    CHECK_STEP(cancelled && cancelled->failed());
    CHECK_STEP(cancelled->error().reason.code() == caors::make_error_code(caors::errc::cancelled));
    CHECK_STEP(!root.close_status().drained());
#ifdef __EMSCRIPTEN__
    // 不依赖绘制帧。用无关定时器确认请求关闭后宿主仍能运行。
    emscripten_async_call(
        [](void* data) {
          static_cast<session*>(data)->external_event = true;
          std::puts("host-event");
        },
        this, 0);
#else
    external_event = true;
#endif
  }

  void stop() {
    root.request_close();
    root.request_close();
    step = phase::closing;
  }

  bool tick() {
#ifdef __EMSCRIPTEN__
    // 末帧后暂停库推进，等待独立宿主事件。真实队列完成通知此时仍被测试页保留。
    if (holding_window && !EM_ASM_INT({ return Module["windowEvent"] ? 1 : 0; }))
      return false;
#endif
    if (startup && !external_event)
      return false;
    root.poll();
    switch (step) {
    case phase::initial: {
#ifdef __EMSCRIPTEN__
      if (incompatible) {
        auto denied = incompatible_request.try_take();
        if (!denied)
          return false;
        CHECK_STEP(denied->failed() && denied->error().reason.code() ==
                                           caors::make_error_code(caors::errc::unsupported));
        incompatible.reset();
      }
#endif
      auto ready = opening.try_take();
      if (!ready)
        return false;
      if (!ready->ok()) {
        std::fprintf(stderr, "device failed: stage=%u code=%d\n",
                     static_cast<unsigned>(ready->error().stage), ready->error().reason.value());
        std::abort();
      }
      borrowed = ready->value().default_queue();
      first.emplace(std::move(*ready).value());
      if (stress.batches) {
        step = phase::stressing;
        break;
      }
      windows.check(*first);
      CHECK_STEP(first->limits().max_buffer_size >= 256);
      CHECK_STEP(borrowed.check(*first, gpu::queue_operation::compute).ok());
      CHECK_STEP(borrowed.check(*first, static_cast<gpu::queue_operation>(255)).failed());
      CHECK_STEP(first->error().ok());
      if (loss_order) {
        std::puts("inject-loss");
        if (loss_order == 1)
          stop();
        else
          step = phase::loss;
        break;
      }
      gpu::device_desc impossible{};
      impossible.required_limits.max_buffer_size = (std::numeric_limits<std::uint64_t>::max)();
      selecting = root.request_adapter(impossible);
      step = phase::selecting;
      break;
    }
    case phase::stressing:
      if (stress.tick(*first))
        stop();
      break;
    case phase::selecting: {
      auto selected = selecting.try_take();
      if (!selected)
        return false;
      if (!selected->ok()) {
        CHECK_STEP(!retried);
        CHECK_STEP(selected->error().reason.code() ==
                   caors::make_error_code(caors::errc::unsupported));
        retried = true;
        if (windows.left) {
          gpu::surface_ref refs[] = {windows.left->ref(), windows.right->ref()};
          selecting = root.request_adapter({.required_surfaces = refs});
        } else
          selecting = root.request_adapter({});
        return false;
      }
      CHECK_STEP(retried);
      auto adapter = std::move(*selected).value();
      windows.check(adapter);
      CHECK_STEP(adapter.limits().max_buffer_size >= 256);
      gpu::device_desc too_large{};
      too_large.required_limits.max_buffer_size = (std::numeric_limits<std::uint64_t>::max)();
      rejected = adapter.request_device(too_large);
      gpu::device_desc desc{};
      desc.required_limits.max_buffer_size = 256;
      gpu::surface_ref refs[2];
      if (windows.left) {
        refs[0] = windows.left->ref();
        refs[1] = windows.right->ref();
        desc.required_surfaces = refs;
      }
      desc.budget.resources = 1024 * 1024;
      desc.budget.staging = 0;
      desc.budget.readback = 0;
      opening = adapter.request_device(desc);
      // 第二次请求只依赖右侧目标。左侧关闭不能撤销它。
      if (windows.right)
        desc.required_surfaces = std::span(refs).subspan(1);
      duplicate = adapter.request_device(desc);
      step = phase::creating;
      break;
    }
    case phase::creating: {
      if (!checked_limits) {
        auto denied = rejected.try_take();
        if (!denied)
          return false;
        CHECK_STEP(denied->failed());
        CHECK_STEP(denied->error().stage == gpu::request_stage::device);
        CHECK_STEP(denied->error().required > denied->error().available);
        checked_limits = true;
      }
      auto ready = opening.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      second.emplace(std::move(*ready).value());
      windows.check(*second);
      auto repeated = opening.try_take();
      CHECK_STEP(repeated && repeated->failed() &&
                 repeated->error().issue == gpu::request_issue::already_taken);
      CHECK_STEP(second->limits().max_buffer_size >= 256);
      CHECK_STEP(borrowed.check(*second, gpu::queue_operation::graphics).failed());
      auto invalid = first->request_buffer({}).try_take();
      CHECK_STEP(invalid && invalid->failed() &&
                 invalid->error().stage == gpu::request_stage::buffer);
      auto oversized = first->request_buffer({UINT64_MAX, desc.usage}).try_take();
      CHECK_STEP(oversized && oversized->failed() &&
                 oversized->error().available == first->limits().max_buffer_size);
      if (inject_buffer)
        invalid_native = first->request_buffer(desc);
      allocating = first->request_buffer(desc);
      auto abandoned = first->request_buffer(desc);
      abandoned.cancel();
      auto cancelled = abandoned.try_take();
      CHECK_STEP(cancelled && cancelled->failed());
      step = phase::buffers;
      break;
    }
    case phase::buffers: {
      if (!windows.configure(*first, *second))
        return false;
      if (inject_buffer) {
        auto rejected_buffer = invalid_native.try_take();
        if (!rejected_buffer)
          return false;
        CHECK_STEP(rejected_buffer->failed());
        CHECK_STEP(rejected_buffer->error().stage == gpu::request_stage::buffer);
        CHECK_STEP(rejected_buffer->error().reason.code() ==
                   caors::make_error_code(caors::errc::backend_failure));
        inject_buffer = false;
        std::puts("buffer-rejected");
      }
      auto ready = allocating.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto buffer = std::move(*ready).value();
      auto id = buffer.ref();
      survivor = std::move(buffer);
      CHECK_STEP(buffer.empty() && first->contains(id) && !second->contains(id));
      auto strict = desc;
      strict.memory = gpu::memory_intent::readback;
      strict.require_mapping = true;
      CHECK_STEP(first->request_buffer(strict).try_take()->error().reason.code() ==
                 caors::make_error_code(caors::errc::unsupported));
      survivor.reset();
      CHECK_STEP(!first->contains(id) && first->query_access(id).failed());
      gpu::texture_desc td{};
      td.usage = gpu::texture_usage::render_attachment | gpu::texture_usage::copy_src |
                 gpu::texture_usage::sampled;
      CHECK_STEP(first->request_texture(td).try_take()->failed());
      auto unknown = td;
      unknown.width = unknown.height = 4;
      unknown.format = static_cast<gpu::texture_format>(255);
      CHECK_STEP(first->request_texture(unknown).try_take()->failed());
      if (windows.right)
        pipelines.format = td.format = gpu::texture_format::bgra8_unorm;
      td.width = 64;
      td.height = 32;
      td.layers = 3;
      td.mip_levels = 8;
      CHECK_STEP(first->request_texture(td).try_take()->failed());
      td.mip_levels = 7;
      image_request = first->request_texture(td);
      step = phase::image;
      break;
    }
    case phase::image: {
      auto ready = image_request.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto image = std::move(*ready).value();
      auto id = image.ref();
      auto shape = first->describe(id).value();
      CHECK_STEP(shape.width == 64 && shape.layers == 3 && shape.mip_levels == 7);
      auto check_shape = [&](gpu::texture_desc desc) {
        rg::builder builder;
        auto slot = builder.import_texture("image", desc).value();
        CHECK_STEP(builder.read(builder.add_pass("sample").value(), slot.initial()).ok());
        rg::binding inputs[] = {{slot, id}};
        return std::move(builder).finish().value().validate_imports(*first, inputs);
      };
      shape.usage = gpu::texture_usage::sampled;
      CHECK_STEP(check_shape(shape).ok());
      auto wrong = shape;
      wrong.layers--;
      CHECK_STEP(check_shape(wrong).error() == rg::issue::incompatible_resource);
      wrong = shape;
      wrong.usage = gpu::texture_usage::copy_dst;
      CHECK_STEP(check_shape(wrong).error() == rg::issue::incompatible_resource);
      wrong = shape;
      wrong.format = shape.format == gpu::texture_format::rgba8_unorm
                         ? gpu::texture_format::bgra8_unorm
                         : gpu::texture_format::rgba8_unorm;
      CHECK_STEP(check_shape(wrong).error() == rg::issue::incompatible_resource);
      CHECK_STEP(first->contains(id) && !second->contains(id));
      CHECK_STEP(second->request_texture_view(id).try_take()->failed());
      auto rejected = first->request_texture_view(id, {6, 2}).try_take();
      CHECK_STEP(rejected && rejected->failed() &&
                 rejected->error().stage == gpu::request_stage::texture_view);
      CHECK_STEP(first->request_texture_view(id, {0, 1, 2, UINT32_MAX}).try_take()->failed());
      pipelines.colors[0] = first->request_texture_view(id, {1, 1, 0, 1});
      pipelines.colors[1] = first->request_texture_view(id, {1, 1, 1, 1});
      bindings.view_request = first->request_texture_view(id, {0, 1, 0, 1});
      full_request = first->request_texture_view(id);
      view_request = first->request_texture_view(id, {6, 1, 2, 1});
      image.reset();
      CHECK_STEP(check_shape(shape).error() == rg::issue::expired_resource);
      CHECK_STEP(!first->contains(id));
      CHECK_STEP(first->request_texture_view(id).try_take()->failed());
      step = phase::views;
      break;
    }
    case phase::views: {
      if (!full.empty() || take_full()) {
        auto ready = view_request.try_take();
        if (!ready)
          return false;
        CHECK_STEP(ready->ok());
        auto view = std::move(*ready).value();
        auto id = view.ref();
        CHECK_STEP(first->contains(id) && !second->contains(id));
        view.reset();
        CHECK_STEP(!first->contains(id) && first->contains(full.ref()));
      } else
        return false;
      gpu::sampler_desc filtering{};
      filtering.mag_filter = static_cast<gpu::filter_mode>(255);
      auto failed = first->request_sampler(filtering).try_take();
      CHECK_STEP(failed && failed->failed() &&
                 failed->error().stage == gpu::request_stage::sampler);
      filtering.min_filter = filtering.mag_filter = filtering.mip_filter = gpu::filter_mode::linear;
      filtering.address_u = gpu::address_mode::repeat;
      filtering.address_v = gpu::address_mode::mirror_repeat;
      sampler_request = first->request_sampler(filtering);
      step = phase::sampling;
      break;
    }
    case phase::sampling: {
      auto ready = sampler_request.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto id = ready->value().ref();
      auto moved = std::move(*ready).value();
      CHECK_STEP(first->contains(id) && !second->contains(id));
      moved.reset();
      CHECK_STEP(!first->contains(id));
#ifdef __EMSCRIPTEN__
      auto wrong = gpu::shader_code::validated_spirv(compute_words);
      invalid_module =
          first->request_shader_module(gpu::shader_code::wgsl("@compute fn broken( {"));
      std::string temporary(compute_text);
      valid_module = first->request_shader_module(gpu::shader_code::wgsl(temporary));
#else
      auto wrong = gpu::shader_code::wgsl(compute_text);
      auto truncated = std::span(compute_words).first(6);
      invalid_module = first->request_shader_module(gpu::shader_code::validated_spirv(truncated));
      auto temporary = std::to_array(compute_words);
      valid_module = first->request_shader_module(gpu::shader_code::validated_spirv(temporary));
#endif
      auto mismatch = first->request_shader_module(wrong).try_take();
      CHECK_STEP(mismatch && mismatch->failed());
      CHECK_STEP(mismatch->error().issue == gpu::request_issue::wrong_shader_target);
      step = phase::modules;
      break;
    }
    case phase::modules: {
      if (!saw_invalid) {
        auto bad = invalid_module.try_take();
        if (!bad)
          return false;
        CHECK_STEP(bad->failed() && bad->error().stage == gpu::request_stage::shader_module);
        CHECK_STEP(bad->error().issue == gpu::request_issue::invalid_shader);
#ifdef __EMSCRIPTEN__
        CHECK_STEP(bad->error().line == 1 && bad->error().column > 0);
#endif
        saw_invalid = true;
      }
      auto ready = valid_module.try_take();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok());
      auto module = std::move(*ready).value();
      auto id = module.ref();
      CHECK_STEP(first->contains(id) && !second->contains(id));
      module.reset();
      CHECK_STEP(!first->contains(id));
#ifdef __EMSCRIPTEN__
      auto cancelled = first->request_shader_module(gpu::shader_code::wgsl(compute_text));
#else
      auto cancelled =
          first->request_shader_module(gpu::shader_code::validated_spirv(compute_words));
#endif
      cancelled.cancel();
      CHECK_STEP(cancelled.try_take()->failed());
      bindings.start(*first);
      step = phase::layouts;
      break;
    }
    case phase::layouts:
      if (!bindings.bind(*first, *second))
        return false;
      step = phase::groups;
      break;
    case phase::groups: {
      if (!bindings.done(*first, *second))
        return false;
      if (first->pipeline_limits().driver_cache) {
        auto snapshot = first->export_driver_cache();
        CHECK_STEP(snapshot.ok());
        auto bytes = snapshot.value().view();
        CHECK_STEP(bytes.size() >= 56);
        CHECK_STEP(first->import_driver_cache(bytes.first(bytes.size() - 1)).failed());
        // 分别破坏封装、驱动版本、校验值、设备标识与最后一个负载字节。
        for (std::size_t i :
             {std::size_t{0}, std::size_t{8}, std::size_t{16}, std::size_t{36}, bytes.size() - 1}) {
          bytes[i] ^= std::byte{1};
          auto rejected_cache = first->import_driver_cache(bytes);
          CHECK_STEP(rejected_cache.failed() &&
                     rejected_cache.error().code() ==
                         caors::make_error_code(caors::errc::invalid_argument));
          bytes[i] ^= std::byte{1};
        }
      } else {
        auto unavailable = first->import_driver_cache({});
        CHECK_STEP(unavailable.failed() &&
                   unavailable.error().code() == caors::make_error_code(caors::errc::unsupported));
      }
      pipelines.start(*first, *second);
      step = phase::prepare;
      break;
    }
    case phase::prepare:
      if (!pipelines.prepare(*first))
        return false;
      step = phase::create;
      break;
    case phase::create:
      if (!pipelines.create(*first, *second))
        return false;
      step = phase::pipelines;
      break;
    case phase::pipelines: {
      if (!pipelines.done(*first, *second))
        return false;
      recordings.start(*first, *second);
      step = phase::recording;
      break;
    }
    case phase::recording:
      if (!recordings.run(*first, *second))
        return false;
      step = phase::completion;
      break;
    case phase::completion: {
      if (!recordings.completed->status())
        return false;
      CHECK_STEP(observe(borrowed, *recordings.completed));
      if (!transfers.run(*first, pipelines.format))
        return false;
      // verified 成功后会归还观察者，须在其他可能等待的步骤之后调用。
      auto stats = first->memory_usage().value();
      if (stats.staging.in_flight || stats.readback.in_flight)
        return false;
      CHECK_STEP(stats.staging.backing && stats.staging.reusable && !stats.staging.logical);
      CHECK_STEP(!stats.readback.backing);
      auto tail = recordings.tail->status();
      if (!tail || !pipelines.measured(*first) || !pipelines.verified())
        return false;
      CHECK_STEP(tail->ok() && tail->value().bytes.view().back() == std::byte{73});
      graph_case.start(*first);
      step = phase::graph_execution;
      break;
    }
    case phase::graph_execution: {
      if (!graph_case.step(*first, *second))
        return false;
      auto usage = gpu::buffer_usage::copy_src | gpu::buffer_usage::copy_dst |
                   gpu::buffer_usage::vertex | gpu::buffer_usage::index;
      geometry_request = first->request_buffer({60, usage});
      step = phase::geometry;
      break;
    }
    case phase::geometry: {
      constexpr std::uint16_t indices[] = {0, 1, 2, 2, 3, 0};
      if (!geometry_bytes) {
        auto result = geometry_request.try_take();
        if (!result)
          return false;
        CHECK_STEP(result->ok());
        auto owner = std::move(*result).value();
        auto id = owner.ref();
        CHECK_STEP(rd::geometry_buffer::adopt(*second, std::move(owner)).failed());
        CHECK_STEP(!owner.empty());
        auto model = [&]() {
          auto data = rd::geometry_buffer::adopt(*first, std::move(owner)).value();
          rd::vertex_stream streams[] = {{data, 0, 12}};
          rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3}};
          rd::index_stream elements{data, 48, 6, rd::index_format::uint16};
          auto quad = rd::geometry::create(*first, 4, streams, attrs, elements).value();
          rd::primitive parts[] = {{quad, 0, 3, 0}, {quad, 3, 3, 1}};
          CHECK_STEP(rd::mesh::create(*second, parts, 2).failed());
          CHECK_STEP(rd::mesh::create(*first, parts, 1).failed());
          return rd::mesh::create(*first, parts, 2).value();
        }();
        CHECK_STEP(owner.empty() && first->contains(id));
        CHECK_STEP(model.primitives().size() == 2 && model.material_slots() == 2);
        auto& index = *model.primitives().back().source.indices();
        auto encoder = first->create_command_encoder().value();
        CHECK_STEP(
            encoder
                .upload_buffer(index.buffer.ref(), index.offset, std::as_bytes(std::span(indices)))
                .ok());
        CHECK_STEP(encoder.read_buffer(index.buffer.ref(), index.offset, sizeof indices).ok());
        auto command = std::move(encoder).finish().value();
        gpu::resource_info path[2]{};
        CHECK_STEP(first->inspect(id, path).value().written == 1);
        auto record = path[0].id;
        CHECK_STEP(record && path[0].public_ids == 1 && second->inspect(id, path).failed());
        model = {};
        CHECK_STEP(!first->contains(id) && first->inspect(id, path).failed());
        auto recorded = command.inspect(path).value();
        CHECK_STEP(recorded.written == 2 && !recorded.truncated);
        CHECK_STEP(path[0].id == record && path[1].id == record && !path[0].public_ids);
        auto submitted = borrowed.submit(command);
        CHECK_STEP(submitted.status == gpu::submit_status::accepted && submitted.download);
        CHECK_STEP(submitted.observer && command.inspect(path).failed());
        auto held = borrowed.inspect(submitted.observer->point(), path).value();
        CHECK_STEP(held.written == 2 && path[1].id == record && !path[1].public_ids);
        std::puts("resource-inspection-ok");
        geometry_bytes = submitted.download;
        return false;
      }
      auto ready = geometry_bytes->status();
      if (!ready)
        return false;
      CHECK_STEP(ready->ok() && std::ranges::equal(ready->value().bytes.view(),
                                                   std::as_bytes(std::span(indices))));
      geometry_bytes.reset();
      std::puts("geometry-retained-ok");
      materials.start(*first);
      step = phase::materials;
      break;
    }
    case phase::materials: {
      if (!residency.advance(*second))
        return false;
#ifdef GPU_TEST_IMGUI
      if (!ui.advance(*first, *second))
        return false;
#endif
      if (!materials.advance(*first, *second) || !unlit.advance(*first))
        return false;
      mask.emplace();
      step = phase::coverage;
      break;
    }
    case phase::coverage: {
      if (!mask->advance(*first))
        return false;
      mask.reset();
#ifdef GRANIT_TEST_RELOAD_STAGES
      reload.emplace();
      reload->start(*first);
      step = phase::updating;
      break;
    }
    case phase::updating: {
      if (!reload->advance(*first))
        return false;
#endif
      step = phase::display;
      break;
    }
    case phase::display: {
      auto frame = recordings.frames->try_begin();
      if (frame.failed()) {
        CHECK_STEP(frame.error().issue == gpu::frame_issue::busy);
        return false;
      }
      if (windows.chain) {
        auto& chain = *windows.chain;
        if (chain.state() == gpu::target_state::outdated) {
          CHECK_STEP(chain.request_reconfigure(windows.config).ok());
          return false;
        }
        auto acquired = chain.try_acquire();
        if (acquired.failed()) {
          CHECK_STEP(acquired.error().issue == gpu::acquire_issue::not_ready);
          return false;
        }
        auto image = std::move(acquired).value();
        auto encoder = frame.value().create_command_encoder().value();
        frame.value().end();
        auto color = chain.configuration().value().color.format;
        auto pipeline =
            color == pipelines.format ? pipelines.graphics.ref() : pipelines.mismatch.ref();
        const gpu::bind_group_ref groups[] = {pipelines.sampling[0].ref(),
                                              pipelines.sampling[0].ref()};
        const std::uint32_t offsets[] = {pipelines.tint_offset[0], 0};
        CHECK_STEP(
            encoder.begin_render_pass(image.view(), gpu::attachment_load::clear, groups).ok());
        CHECK_STEP(encoder.draw(pipeline, 3, offsets).ok());
        CHECK_STEP(encoder.end_pass().ok());
        auto commands = std::move(encoder).finish().value();
#ifdef __EMSCRIPTEN__
        holding_window = true;
        std::puts("hold-window-progress");
#endif
        auto submitted = borrowed.submit(commands);
        CHECK_STEP(submitted.observer);
        auto result = chain.present(image, submitted.observer->point());
        CHECK_STEP(result.error.ok() && image.empty());
        std::puts("window-draw-ok");
        chain.request_close();
        CHECK_STEP(chain.configuration().failed());
      }
      auto pending = first->request_buffer(desc);
      first->request_close();
      CHECK_STEP(first->pipeline_limits().max_bind_groups == 0);
      CHECK_STEP(first->export_driver_cache().failed() && first->import_driver_cache({}).failed());
      CHECK_STEP(first->create_command_encoder().failed());
      auto closed = borrowed.submit(recordings.held);
      CHECK_STEP(closed.status == gpu::submit_status::rejected_reusable &&
                 closed.issue == gpu::submit_issue::closed && closed.reason.failed());
      CHECK_STEP(pending.try_take()->failed());
      CHECK_STEP(first->request_buffer(desc).try_take()->error().issue ==
                 gpu::request_issue::closed);
      CHECK_STEP(borrowed.check(*first, gpu::queue_operation::graphics).failed());
      step = phase::returning;
      break;
    }
    case phase::returning:
      CHECK_STEP(!first->close_status().drained());
#ifdef __EMSCRIPTEN__
      if (holding_window) {
        CHECK_STEP(!windows.chain->close_status().drained());
        holding_window = false;
        std::puts("release-window-progress");
        return false;
      }
#endif
      if (first->close_status().blocked_on() != gpu::close_blocker::recording)
        return false;
#ifndef __EMSCRIPTEN__
      std::thread([work = std::move(recordings.held)]() mutable { work.reset(); }).join();
#else
      recordings.held.reset();
#endif
      step = phase::local_close;
      break;
    case phase::local_close:
      if (!checked_duplicate) {
        auto result = duplicate.try_take();
        if (!result)
          return false;
#ifdef __EMSCRIPTEN__
        if (!reselected) {
          CHECK_STEP(result->failed() &&
                     result->error().issue == gpu::request_issue::adapter_consumed);
          duplicate = root.request_device();
          reselected = true;
          return false;
        }
#endif
        CHECK_STEP(result->ok());
        checked_duplicate = true;
      }
      if (!first->close_status().drained())
        return false;
      CHECK_STEP(recordings.frames->close_status().drained());
      CHECK_STEP(pipelines.saved.view().size() == 48 && pipelines.saved.view()[0] == std::byte{21});
      CHECK_STEP(second->default_queue().check(*second, gpu::queue_operation::transfer).ok());
      CHECK_STEP(!second->close_status().drained());
      CHECK_STEP(!first->contains(full.ref()));
      full.reset();
#ifdef GRANIT_TEST_RELOAD_STAGES
      opening = root.request_device();
      step = phase::reopening;
      break;
    case phase::reopening: {
      auto opened = opening.try_take();
      if (!opened)
        return false;
      CHECK_STEP(opened->ok());
      rebuilt.emplace(std::move(*opened).value());
      reload->start(*rebuilt);
      step = phase::rebuilding;
      break;
    }
    case phase::rebuilding:
      if (!reload->advance(*rebuilt))
        return false;
      reload.reset();
#endif
      // 请求进入后端后即撤销观察，实例仍必须能排空。
      {
        auto abandoned = root.request_device();
        root.poll();
      }
      stop();
      break;
    case phase::loss:
      if (!first->close_status().device_lost())
        return false;
      CHECK_STEP(first->error().failed());
      stop();
      break;
    case phase::closing:
      if (stress.batches)
        CHECK_STEP(stress_case::clock::now() < stress.deadline);
      if (!root.close_status().drained())
        return false;
      CHECK_STEP(root.close_status().error().failed() == (loss_order != 0));
      CHECK_STEP(root.close_status().device_lost() == (loss_order != 0));
      char report[128];
      auto text = root.close_status().format_fault(report);
      CHECK_STEP(text.empty() == (loss_order == 0));
      if (loss_order) {
        CHECK_STEP(text.starts_with("first=device_lost "));
        CHECK_STEP(text.ends_with("device_lost=true blocked_on=none drained=true"));
        std::puts("fault-report-ok");
        CHECK_STEP(first->close_status().first_fault() == gpu::close_fault::device_lost);
        CHECK_STEP(first->close_status().drained());
        CHECK_STEP(first->error().failed());
      }
      CHECK_STEP(!second || second->close_status().drained());
      CHECK_STEP(root.close_status().blocked_on() == gpu::close_blocker::none);
      CHECK_STEP(root.close_status().first_fault() ==
                 (loss_order ? gpu::close_fault::device_lost : gpu::close_fault::none));
      if (transfers.saved)
        for (unsigned i = 0; i < 4; ++i)
          CHECK_STEP(transfers.saved->bytes.view()[i] == std::byte(i + 8));
      if (stress.batches) {
        CHECK_STEP(first->close_status().drained() && first->memory_usage().failed());
        std::puts("stress-drained");
      }
      windows.release();
      if (startup)
        std::puts("startup-drained");
      auto refused = root.request_device().try_take();
      CHECK_STEP(refused && refused->failed());
      CHECK_STEP(refused->error().issue == gpu::request_issue::closed);
      return true;
    }
    return false;
  }
  gpu::texture_view full;
  bool take_full() {
    auto ready = full_request.try_take();
    if (!ready)
      return false;
    CHECK_STEP(ready->ok());
    full = std::move(*ready).value();
    return true;
  }
  gpu::device_request duplicate;
  bool checked_duplicate = false;
#ifdef __EMSCRIPTEN__
  bool reselected = false;
#endif
  gpu::device_request rejected;
  bool checked_limits = false;
  bool retried = false;
};
} // namespace

#ifdef GRANIT_TEST_ASYNC
bool tick_async_gpu();
#endif

int main(int argc, char** argv) {
  gpu::instance_desc config;
  bool surfaces = false;
#if defined(_WIN32) || defined(__EMSCRIPTEN__) || defined(GPU_TEST_XCB)
  surfaces = argc > 2 && std::string_view(argv[2]) == "surfaces";
#ifdef _WIN32
  gpu::surface_kind kinds[] = {gpu::surface_kind::win32};
#ifdef GPU_TEST_SDL3
  if (surfaces) {
    CHECK_STEP(SDL_Init(SDL_INIT_VIDEO));
    kinds[0] = sdl::presentation_source().value();
  }
#endif
#elif defined(GPU_TEST_XCB)
  gpu::surface_kind kinds[] = {gpu::surface_kind::xcb};
#else
  gpu::surface_kind kinds[] = {gpu::surface_kind::canvas};
#endif
  if (surfaces)
    config.presentation_sources = kinds;
#endif
  auto created = gpu::create_instance(config);
  CHECK_STEP(created.ok());
  const bool startup = argc > 2 && std::string_view(argv[2]) == "startup";
  const bool live = argc > 1 && std::string_view(argv[1]) == "--live";
  const auto mode = live && argc > 2 ? std::string_view(argv[2]) : std::string_view{};
  const unsigned batches = mode == "stress" ? 256 : mode == "stress-long" ? 4096 : 0;
#ifdef __EMSCRIPTEN__
  if (live) {
    static std::optional<session> app;
#ifdef GRANIT_TEST_ASYNC
    static const bool check_async = mode.empty() || surfaces;
#endif
    app.emplace(std::move(created).value(), true, batches);
    if (surfaces)
      app->open_windows();
    else if (startup)
      app->exit_during_startup();
    else if (argc > 2 && std::string_view(argv[2]) == "buffer-error")
      app->inject_buffer = true;
    else if (argc > 2 && !batches)
      app->loss_order = std::string_view(argv[2]) == "close-first" ? 1 : 2;
    emscripten_set_main_loop(
        [] {
          if (app && !app->tick())
            return;
          app.reset();
#ifdef GRANIT_TEST_ASYNC
          if (check_async && !tick_async_gpu())
            return;
#endif
          emscripten_cancel_main_loop();
          std::puts("gpu-live-ok");
        },
        100, 0);
    return 0;
  }
#endif
  session app_local(std::move(created).value(), live, batches);
  if (surfaces)
    app_local.open_windows();
  if (startup)
    app_local.exit_during_startup();
#ifdef _WIN32
  unsigned polls = 0;
#endif
  while (!app_local.tick()) {
#ifdef _WIN32
#ifdef GPU_TEST_SDL3
    if (surfaces)
      SDL_PumpEvents();
#endif
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
#endif
#ifdef __EMSCRIPTEN__
    // 无设备用例在首次推进前已关闭，不允许依赖浏览器事件。
    return 1;
#else
#ifdef _WIN32
    // 避免每个异步步骤都等待一个系统定时周期。每步仍处理消息，空转次数有上限。
    if (++polls < 8)
      continue;
    polls = 0;
#endif
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
#endif
  }
#if defined(GRANIT_TEST_ASYNC) && !defined(__EMSCRIPTEN__)
  if (live && mode.empty())
    while (!tick_async_gpu())
      std::this_thread::yield();
#endif
  std::puts(live ? "gpu-live-ok" : "gpu-close-ok");
}
