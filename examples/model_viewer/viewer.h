// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/desktop_wait.h"
#include "../common/orbit_camera.h"
#include "application.h"
#include "decode_job.h"
#include "model.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/platform/detection.h>
#include <caors/profiling/profiling.h>
#include <cmath>
#include <cstdio>
#include <granit/integrations/caors/standard_async.h>
#include <granit/integrations/imgui/renderer.h>
#include <granit/integrations/sdl3/gpu_surface.h>
#include <granit/rendering/geometry_upload.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
#include <source_location>
#include <standard.h>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace rd = granit::rendering;
namespace gpu = granit::gpu;
namespace rg = granit::render_graph;
namespace sdl = granit::integration::sdl3;
namespace ui = granit::integration::imgui;
constexpr auto hdr = gpu::texture_format::rgba16_float;
constexpr auto rgba = gpu::texture_format::rgba8_unorm;
constexpr unsigned width = 768, height = 512;
constexpr gpu::pixel_extent secondary_size{512, 384};
using granit_examples::check;
using granit_examples::get;
using viewer::next_tick;
using viewer::stopped;

template <class T, class... E>
T completed(caors::result<T, std::variant<E...>> result,
            std::source_location where = std::source_location::current()) {
  if (!result) {
    if (auto* failure = std::get_if<caors::operation_failure>(&result.error());
        failure && failure->code == caors::operation_errc::cancelled)
      throw stopped{};
    std::visit([&](const auto& error) { granit_examples::fail(error, where); }, result.error());
  }
  return std::move(result).value();
}

struct download {
  rd::key<rg::version> input;
  rd::readiness prepare(const rd::feature_input& ctx) const {
    return ctx.inputs.get(input) ? rd::readiness::ready : rd::readiness::missing_input;
  }
  bool build(const rd::feature_input& ctx, rd::blackboard&, rg::builder& graph) const {
    auto src = *ctx.inputs.get(input);
    return graph.read_texture("readback", src).ok();
  }
};

struct host {
  gpu::instance root;
  const char* environment = nullptr;
  granit_examples::orbit_camera orbit{};
  float exposure{.45f}, light = 4;
  gpu::pixel_extent extent{width, height};
  float aspect() const { return float(extent.width) / extent.height; }
  int drag = -1;
  bool process_events() {
    SDL_Event e;
    auto& io = ImGui::GetIO();
    for (unsigned remaining = 128; remaining && SDL_PollEvent(&e); --remaining) {
      if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE))
        return false;
      if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST || e.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        drag = -1;
        for (int i = 0; i < 3; ++i)
          io.AddMouseButtonEvent(i, false);
      }
      if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && !io.WantCaptureKeyboard) {
        if (e.key.key == SDLK_HOME)
          orbit.reset();
        if (e.key.key == SDLK_F)
          orbit.focus(aspect());
      }
      if (e.type == SDL_EVENT_MOUSE_MOTION) {
        io.AddMousePosEvent(e.motion.x, e.motion.y);
        if (drag == 2)
          orbit.pan(e.motion.xrel, e.motion.yrel, extent.height);
        else if (drag >= 0)
          orbit.orbit(e.motion.xrel, e.motion.yrel, extent.height);
      }
      if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
        int button = e.button.button == SDL_BUTTON_LEFT     ? 0
                     : e.button.button == SDL_BUTTON_RIGHT  ? 1
                     : e.button.button == SDL_BUTTON_MIDDLE ? 2
                                                            : -1;
        if (button < 0)
          continue;
        io.AddMousePosEvent(e.button.x, e.button.y);
        io.AddMouseButtonEvent(button, e.button.down);
        if (e.button.down && !io.WantCaptureMouse)
          drag = button;
        if (!e.button.down && drag == button)
          drag = -1;
      }
      if (e.type == SDL_EVENT_MOUSE_WHEEL) {
        float delta = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
        if (io.WantCaptureMouse)
          io.AddMouseWheelEvent(e.wheel.x, delta);
        else
          orbit.zoom(delta);
      }
    }
    return true;
  }
};
// 窗口由宿主持有，先排空 Surface，最后才允许 SDL 销毁窗口。
struct display {
  gpu::surface target;
  gpu::swapchain chain;
  gpu::swapchain_desc config;
  rd::post_filter encode;

  caors::task<void> settle() {
    while (chain.state() == gpu::target_state::reconfiguring) {
      co_await next_tick();
    }
  }
  caors::task<std::optional<gpu::acquired_image>> acquire() {
    for (;;) {
      auto got = chain.try_acquire();
      if (got.failed()) {
        if (got.error().issue == gpu::acquire_issue::outdated)
          co_return std::nullopt;
        check(got.error().issue == gpu::acquire_issue::not_ready);
        co_await next_tick();
        continue;
      }
      co_return get(std::move(got));
    }
  }
  caors::task<bool> show(gpu::device& d, rg::execution& exec, gpu::acquired_image& image) {
    auto sent = get(exec.submit(d, image));
    while (sent.retry_after_poll()) {
      co_await next_tick();
      sent = get(exec.submit(d, image));
    }
    granit_examples::check_submit(sent);
    check(!sent.download);
    // 队列接纳后只重试呈现，绝不重放同一批命令。
    for (;;) {
      auto result = chain.present(image, sent.observer->point());
      if (result.disposition == gpu::present_disposition::retained &&
          result.error.code() == caors::make_error_code(caors::errc::pending)) {
        co_await next_tick();
        continue;
      }
      if (result.state == gpu::target_state::outdated)
        co_return false;
      check(result.error.ok() && image.empty());
      co_return true;
    }
  }
};
using viewer_decoder::usage;
struct image_request {
  std::shared_ptr<viewer::image> src;
  unsigned uses{}, mip_mask{};
  bool used_by(const viewer::maps& m) const {
    return m.base.source == src || m.emission.source == src || m.metal.source == src ||
           m.normal.source == src || m.occlusion.source == src;
  }
};

struct textures {
  struct entry {
    const viewer::image* source;
    usage kind;
    gpu::texture texture;
    gpu::texture_view view;
  };
  caors::vector<entry> entries;
  rd::surface_default_resources defaults;
  struct sampler_entry {
    gpu::sampler_desc desc;
    gpu::sampler sampler;
  };
  caors::vector<sampler_entry> samplers;

  gpu::sampler_ref lookup(const gpu::sampler_desc& desc) const {
    for (const auto& item : samplers) {
      const auto& key = item.desc;
      if (key.min_filter == desc.min_filter && key.mag_filter == desc.mag_filter &&
          key.mip_filter == desc.mip_filter && key.address_u == desc.address_u &&
          key.address_v == desc.address_v && key.address_w == desc.address_w &&
          key.compare == desc.compare && key.min_lod == desc.min_lod && key.max_lod == desc.max_lod)
        return item.sampler.ref();
    }
    return {};
  }

  caors::task<void> prepare_samplers(gpu::device& d, const viewer::maps& m) {
    for (auto* slot : {&m.base, &m.metal, &m.normal, &m.occlusion, &m.emission}) {
      if (!*slot || lookup(slot->sampling) != gpu::sampler_ref{})
        continue;
      auto sampler = completed(co_await d.request_sampler(slot->sampling));
      samplers.push_back({slot->sampling, std::move(sampler)});
    }
  }

  caors::task<void> add(gpu::device& d, const image_request& request,
                        const viewer::decoded_image& decoded) {
    const viewer_decoder::shape base{decoded.width, decoded.height};
    auto pixels = decoded.pixels();
    auto tail = pixels.subspan(base.size());
    check(decoded.mip_mask == request.mip_mask);
    caors::vector<entry> staged;
    for (auto kind : viewer_decoder::channels) {
      if (!(request.uses & bit(kind)))
        continue;
      auto levels = (request.mip_mask & bit(kind)) ? base.levels() : 1u;
      auto format = kind == usage::color ? gpu::texture_format::rgba8_unorm_srgb : rgba;
      auto flags = gpu::texture_usage::sampled | gpu::texture_usage::copy_dst;
      auto texture = completed(
          co_await d.request_texture({base.width, base.height, 1, levels, format, flags}));
      auto shape = base;
      // 首次写入必须覆盖整级。大图的基础级可能恰好占满一个上传批次。
      unsigned level = 0;
      while (level < levels) {
        auto batch = get(d.create_upload_batch());
        if (shape.size() > batch.remaining().bytes)
          throw viewer::image_error("贴图单级超过上传批次容量");
        do {
          auto data = level ? tail : pixels;
          check(data.size() >= shape.size());
          check(batch
                    .upload_texture(texture.ref(), {level, 0, 0, 0, shape.width, shape.height}, {},
                                    data.first(shape.size()))
                    .ok());
          if (level)
            tail = tail.subspan(shape.size());
          shape = shape.next();
          ++level;
        } while (level < levels && batch.remaining().operations &&
                 shape.size() <= batch.remaining().bytes);
        auto commands = get(std::move(batch).finish());
        auto sent = completed(co_await gpu::submit_request{d.default_queue(), std::move(commands)});
        granit_examples::check_submit(sent);
        completed(co_await std::move(*sent.observer));
      }
      auto view = completed(co_await d.request_texture_view(texture.ref()));
      staged.push_back({request.src.get(), kind, std::move(texture), std::move(view)});
    }
    check(tail.empty());
    // 同图的各用途一起进入缓存，保留完整视图之前不允许发布。
    entries.reserve(entries.size() + staged.size());
    for (auto& item : staged)
      entries.push_back(std::move(item));
  }

  std::optional<rd::surface_map> find(const viewer::texture_slot& slot, usage kind) const {
    if (slot)
      for (auto& e : entries)
        if (e.source == slot.source.get() && e.kind == kind)
          return rd::surface_map{e.view.ref(), lookup(slot.sampling)};
    return {};
  }
  rd::surface_maps available(const viewer::maps& m) const {
    return {find(m.base, usage::color), find(m.metal, usage::data), find(m.normal, usage::normal),
            find(m.occlusion, usage::data), find(m.emission, usage::color)};
  }
};

// 先排基色，再合并所有部件对同图的需求。每张图只解码一次。
auto image_queue(const caors::vector<viewer::part>& parts) {
  caors::vector<image_request> queue;
  using maps = viewer::maps;
  for (auto slot : {&maps::base, &maps::metal, &maps::normal, &maps::occlusion, &maps::emission}) {
    auto kind = slot == &maps::normal                            ? usage::normal
                : slot == &maps::base || slot == &maps::emission ? usage::color
                                                                 : usage::data;
    for (auto& part : parts) {
      auto& map = part.textures.*slot;
      if (!map)
        continue;
      auto found =
          std::find_if(queue.begin(), queue.end(), [&](auto& q) { return q.src == map.source; });
      auto& request = found == queue.end() ? queue.emplace_back(image_request{map.source}) : *found;
      request.uses |= bit(kind);
      if (map.sampling.max_lod > .25f)
        request.mip_mask |= bit(kind);
    }
  }
  return queue;
}
auto inputs_for(const viewer::part& part) {
  const auto& m = part.textures;
  return rd::standard_surface::select_inputs(
      rd::surface_map_usage{.base_color = bool(m.base),
                            .metallic_roughness = bool(m.metal),
                            .normal = bool(m.normal),
                            .occlusion = bool(m.occlusion),
                            .emission = bool(m.emission)});
}
caors::task<rd::object> upload(gpu::device& d, const viewer::part& part) {
  rd::vertex_data streams[] = {{std::as_bytes(std::span(part.vertices)), sizeof(viewer::vertex)}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                  {1, 0, 12, rd::vertex_format::float3},
                                  {2, 0, 24, rd::vertex_format::float2},
                                  {3, 0, 32, rd::vertex_format::float4}};
  check(part.vertices.size() <= UINT32_MAX);
  rd::index_data indices{std::as_bytes(std::span(part.indices)), rd::index_format::uint32};
  auto inputs = inputs_for(part);
  auto count = inputs == rd::forward_inputs::basic    ? 2u
               : inputs == rd::forward_inputs::mapped ? 4u
                                                      : 3u;
  auto request =
      get(rd::geometry_upload_request::begin(d, {static_cast<std::uint32_t>(part.vertices.size()),
                                                 streams, std::span(attrs).first(count), indices}));
  auto geo = completed(co_await std::move(request));
  rd::object obj;
  obj.levels = {{0, get(rd::mesh::create(d, geo))}};
  for (unsigned i = 0; i < 16; i++)
    obj.world[i / 4][i % 4] = part.world[i];
  obj.bounds = caors::math::sphere{{0, 0, 0}, 1.4f};
  co_return obj;
}

caors::task<void> publish(textures& cache, gpu::device& d, const viewer::part& part,
                          rd::material_instance& mat, rd::object& obj) {
  using schema = rd::standard_surface;
  rd::surface_values values{part.color,     part.emission,  part.metallic,
                            part.roughness, part.occlusion, part.normal_scale};
  if (part.textures) {
    auto maps = cache.available(part.textures);
    if (part.textures.emission && !maps.emission)
      values.emission = {};
    check(schema::apply(d, mat, values, maps).ok());
  } else
    check(schema::apply(mat, values).ok());
  auto pending =
      get(part.textures ? schema::prepare(d, mat, cache.defaults.refs()) : mat.prepare(d));
  auto ready = completed(co_await std::move(pending));
  check(mat.publish(d, std::move(ready)).ok());
  auto material = get(mat.current(d));
  if (obj.materials.empty())
    obj.materials.push_back(std::move(material));
  else
    obj.materials.front() = std::move(material);
}
// 保留已发布快照直到下一批全部就绪。几何和材质更新使用同一组对象身份。
struct model_stream {
  rd::scene world{2};
  std::optional<rd::snapshot> source;
  caors::vector<rd::object> objects;
  caors::vector<rd::object_id> ids;
  caors::vector<rd::material_instance> materials;
  textures cache;
  caors::vector<image_request> queue;
  std::optional<viewer::decode_job> decoder;
  size_t triangles{}, total{}, loaded{}, failed{};
  size_t processed() const { return loaded + failed; }
  std::uint64_t mip_us{};

  model_stream() {
    get(world.replace({1, 0}, {}));
    source = get(world.publish());
  }

  void initialize(const caors::vector<viewer::part>& parts, granit_examples::orbit_camera& orbit,
                  float aspect) {
    orbit.radius = 0;
    // 加载器已将整个场景居中。按变换后的顶点计算实际包围球。
    for (auto& part : parts) {
      const auto& a = part.world;
      for (auto& v : part.vertices) {
        auto p = v.position;
        auto axis = [&](int i) {
          return a[i] * p[0] + a[i + 4] * p[1] + a[i + 8] * p[2] + a[i + 12];
        };
        orbit.radius = std::max(orbit.radius, std::hypot(axis(0), axis(1), axis(2)));
      }
    }
    check(orbit.radius > 0 && std::isfinite(orbit.radius));
    orbit.focus(aspect);

    total = parts.size();
    queue = image_queue(parts);
  }
  bool ready() const { return total && total == objects.size() && processed() == queue.size(); }

  void draw_status(bool sky) const {
    ImGui::Text("%zu triangles", triangles);
    if (failed)
      ImGui::Text("Skipped textures: %zu", failed);
    if (ready()) {
      ImGui::TextUnformatted(queue.empty() ? "PBR factors" : "PBR / textured");
    } else if (!total) {
      ImGui::TextUnformatted(sky ? "Loading geometry..." : "Preparing lighting...");
    } else {
      if (objects.size() != total)
        ImGui::Text("Meshes %zu / %zu", objects.size(), total);
      else
        ImGui::Text("Textures %zu / %zu", processed(), queue.size());
      ImGui::ProgressBar(float(objects.size() + processed()) / float(total + queue.size()),
                         {-1, 0});
    }
  }
  caors::task<void> advance(const caors::vector<viewer::part>& parts, gpu::device& d,
                            const gpu::shader_library& lib) {
    const rd::sync_point next{1, world.applied().sequence + 1};
    if (objects.size() < total) {
      auto& part = parts[objects.size()];
      objects.push_back(co_await upload(d, part));
      if (part.textures) {
        if (cache.defaults.sampler.empty())
          cache.defaults = completed(co_await rd::create_surface_defaults(d));
        co_await cache.prepare_samplers(d, part.textures);
      }
      materials.emplace_back(get(rd::standard_surface::create(lib, inputs_for(part))));
      co_await publish(cache, d, part, materials.back(), objects.back());
      rd::change add{rd::operation::create, {}, objects.back()};
      ids.push_back(get(world.apply(next, {&add, 1})).front());
      triangles += part.indices.size() / 3;
      source = get(world.publish());
    } else {
      auto& request = queue[processed()];
      try {
        auto pixels = decoder->poll();
        if (!pixels)
          co_return;
        mip_us += pixels->mip_us;
        co_await cache.add(d, request, *pixels);
        caors::vector<rd::change> updates;
        for (size_t i = 0; i < parts.size(); ++i) {
          if (!request.used_by(parts[i].textures))
            continue;
          co_await publish(cache, d, parts[i], materials[i], objects[i]);
          updates.push_back({rd::operation::update, ids[i], objects[i]});
        }
        get(world.apply(next, updates));
        source = get(world.publish());
        ++loaded;
      } catch (const viewer::image_error& error) {
        // 当前帧仍用原快照，后续图片可以继续补齐其他槽。
        ++failed;
        std::fprintf(stderr, "跳过贴图 %zu/%zu: %s\n", processed(), queue.size(), error.what());
      }
#if CAORS_PLATFORM_WEB
      if (ready())
        std::printf("mip-us %llu\n", static_cast<unsigned long long>(mip_us));
#endif
    }
    if (objects.size() == total && processed() < queue.size()) {
      if (!decoder)
        decoder.emplace();
      decoder->start(queue[processed()].src, queue[processed()].mip_mask);
    } else
      decoder.reset();
  }
};

struct overlay {
  ui::renderer renderer;
  explicit overlay(gpu::shader_library lib) : renderer(lib, rgba) {}
  ~overlay() {
    renderer.cancel();
    auto done = renderer.detach(&ImGui::GetPlatformIO().Textures);
    if (done.failed())
      std::fputs("ImGui texture conflict\n", stderr);
  }
};
using window_owner = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
SDL_Surface* update_window(SDL_Window* window, std::span<const std::byte> bytes) {
  auto* surface = SDL_GetWindowSurface(window);
  check(surface && surface->w > 0 && surface->h > 0 &&
        bytes.size() == size_t(surface->w) * surface->h * 4);
  check(SDL_ConvertPixels(surface->w, surface->h, SDL_PIXELFORMAT_RGBA32, bytes.data(),
                          surface->w * 4, surface->format, surface->pixels, surface->pitch));
  check(SDL_UpdateWindowSurface(window));
  return surface;
}

rd::environment_asset environment(const char* path) {
  constexpr unsigned n = 32;
  if (path)
    return get(rd::environment_asset::bake(n, viewer::load_environment(path, n), 128));
  caors::vector<caors::vec3> pixels(6 * n * n);
  // 按世界方向的高度生成天空，让六个面的亮度连续过渡。
  for (unsigned face = 0; face < 6; ++face)
    for (unsigned y = 0; y < n; ++y)
      for (unsigned x = 0; x < n; ++x) {
        float u = (2.f * x + 1) / n - 1, v = (2.f * y + 1) / n - 1;
        float h = (face == 2 ? 1.f : face == 3 ? -1.f : -v) / std::sqrt(1 + u * u + v * v);
        float w = std::pow(.5f + .5f * h, 5.f);
        pixels[(face * n + y) * n + x] =
            caors::vec3{.24f, .32f, .46f} + caors::vec3{.76f, .62f, .34f} * w;
      }
  return get(rd::environment_asset::bake(n, pixels, 128));
}

caors::task<void> render_scene(host& h, window_owner& window, caors::vector<viewer::part> parts,
                               bool direct, auto& output, SDL_Window* second = nullptr,
                               const char* path = nullptr) {
  auto& orbit = h.orbit;
  orbit.radius = 1;
  orbit.focus(h.aspect());
  caors::vector<gpu::surface> surfaces;
  caors::vector<gpu::surface_ref> targets;
  if (direct) {
    for (auto* w : {window.get(), second}) {
      if (!w)
        continue;
      surfaces.push_back(get(sdl::create_surface(h.root, w)));
      targets.push_back(surfaces.back().ref());
    }
  }
  auto progress = [&](const char* message) {
#if CAORS_PLATFORM_WEB
    std::puts(message);
#else
    SDL_SetWindowTitle(window.get(), message);
#endif
  };
  progress("Granit · 正在初始化设备");
  auto opening = h.root.request_device({.required_surfaces = targets});
  auto d = completed(co_await std::move(opening));
  auto lib = get(gpu::shader_library::load_archive(standard_shaders::archive()));
  model_stream model;
  auto filter = [&](rd::post_effect effect,
                    gpu::texture_format format = rgba) -> caors::task<rd::post_filter> {
    auto request = get(rd::post_request::begin(d, lib, effect, format));
    co_return completed(co_await std::move(request));
  };
  auto tone = co_await filter(rd::post_effect::tone_map);
  std::optional<rd::post_filter> encode;
  if (!direct)
    encode = co_await filter(rd::post_effect::encode_srgb);
  caors::vector<display> displays;
  for (auto& surface : surfaces) {
    auto caps = get(d.query_surface(surface.ref()));
    auto size = displays.empty() ? h.extent : secondary_size;
    auto config = get(caps.recommend(size));
    auto request = d.request_swapchain(surface.ref(), config);
    auto chain = completed(co_await std::move(request));
    auto actual = get(chain.configuration());
    auto output_filter = co_await filter(rd::post_effect::encode_srgb, actual.color.format);
    displays.push_back({std::move(surface), std::move(chain), config, std::move(output_filter)});
  }
  std::optional<rd::environment_light> lighting;
  std::optional<rd::forward_renderer> forward;
  rd::forward_view_state views[2];
  overlay panel(lib);
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
  auto& style = ImGui::GetStyle();
  style.WindowRounding = 8;
  style.Colors[ImGuiCol_WindowBg] = {.055f, .067f, .10f, .98f};
  style.Colors[ImGuiCol_TitleBgActive] = style.Colors[ImGuiCol_FrameBg] = {.105f, .125f, .18f, 1};
  style.Colors[ImGuiCol_TitleBg] = {.071f, .086f, .125f, 1};
  style.Colors[ImGuiCol_PlotHistogram] = style.Colors[ImGuiCol_SliderGrab] = {.55f, .46f, .96f, 1};
  Uint64 last = SDL_GetTicks();
  unsigned frame = 0, ready_frames = 0;
  for (;;) {
    co_await next_tick();
    const unsigned index = second && ready_frames % 2 ? 1u : 0u;
    auto& state = views[index];
    gpu::pixel_extent pixels = h.extent;
    if (direct) {
      auto& out = displays[index];
      co_await out.settle();
      if (!second && (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_MINIMIZED)) {
        continue;
      }
      if (out.chain.state() == gpu::target_state::outdated) {
        check(out.chain.request_reconfigure(out.config).ok());
        continue;
      }
      auto actual = get(out.chain.configuration());
      pixels = actual.pixels;
    }
    // 首帧仅画 Canvas。天空、几何、每张已就绪的贴图依次在帧边界发布。
    if (frame && !lighting) {
      rd::environment_request env(d, environment(h.environment));
      lighting.emplace(rd::environment_light{completed(co_await std::move(env)), .7f});
      forward.emplace(get(rd::forward_renderer::create(d, lib, tone, *lighting)));
      progress("Granit · 正在加载模型");
    } else if (lighting && !model.ready()) {
      if (model.objects.empty()) {
        if (path)
          parts = viewer::load(path);
        check(!parts.empty());
        model.initialize(parts, orbit, h.aspect());
      }
      const bool geometry = model.objects.size() < parts.size();
      co_await model.advance(parts, d, lib);
      if (geometry && model.objects.size() == parts.size() && !model.loaded && !model.queue.empty())
        progress("Granit · 正在加载贴图");
    }
    const bool ready = model.ready();
    ++frame;
    if (ready)
      ++ready_frames;
    CAORS_PROFILE_SCOPE("viewer.render");
    io.DisplaySize = {float(pixels.width), float(pixels.height)};
    auto now = SDL_GetTicks();
    io.DeltaTime = std::max(.001f, float(now - last) / 1000);
    last = now;
    ImGui::NewFrame();
    if (!lighting)
      ImGui::GetBackgroundDrawList()->AddRectFilled({0, 0}, io.DisplaySize,
                                                    IM_COL32(14, 17, 26, 255));
    ImGui::SetNextWindowPos({12, 12}, ImGuiCond_Once);
    ImGui::SetNextWindowSize({226, 300}, ImGuiCond_Once);
    if (ImGui::Begin("Granit / Forward PBR")) {
      model.draw_status(bool(lighting));
      ImGui::SliderFloat("Sun", &h.light, 0, 10);
      ImGui::SliderFloat("EV", &h.exposure, -3, 3);
      ImGui::SliderAngle("Yaw", &orbit.yaw, -180, 180);
      ImGui::SliderAngle("Pitch", &orbit.pitch, -89.4f, 89.4f);
      ImGui::SliderFloat("Distance", &orbit.distance, orbit.nearest(), orbit.farthest());
      if (ImGui::Button("Fit (F)"))
        orbit.focus(h.aspect());
      ImGui::SameLine();
      if (ImGui::Button("Home"))
        orbit.reset();
      ImGui::TextUnformatted("Left / right drag: orbit");
      ImGui::TextUnformatted("Middle: pan / wheel: zoom");
    }
    ImGui::End();
    ImGui::Render();
    auto& renderer = panel.renderer;
    check(renderer
              .capture(*ImGui::GetDrawData(), {},
                       ImGui::GetPlatformIO().DrawCallback_ResetRenderState)
              .ok());
    rd::camera camera;
    auto viewpoint = orbit;
    if (index)
      viewpoint.yaw += .8f;
    camera.forward = -viewpoint.direction();
    camera.eye = orbit.target - camera.forward * orbit.distance;
    camera.near_distance = orbit.radius * .05f;
    camera.far_distance = orbit.distance + orbit.radius * 2.1f;
    camera.vertical_fov = orbit.fov;
    camera.horizontal_shift = .23f; // 给左侧面板留空。
    rd::view view;
    check(view.consume(*model.source, camera, pixels).ok());
    rd::forward_recipe recipe{};
    if (lighting && model.objects.empty()) {
      auto sky = get(
          rd::opaque_request::begin_sky(d, hdr, view.inverse_view_projection(), lib, *lighting));
      auto background = completed(co_await std::move(sky));
      recipe = get(rd::forward_recipe::compose(background, tone, {0, h.exposure}));
    } else if (forward) {
      check(forward
                ->begin(d, state,
                        {.scene_view = view,
                         .sun = {{.5f, -.8f, -1}, h.light},
                         .shadows = {.resolution = 1024, .cascade_count = 1, .depth_bias = .004f},
                         .exposure = {0, h.exposure}})
                .ok());
      recipe = completed(co_await state.wait());
    }
    while (!get(renderer.advance(d)))
      co_await next_tick();
    check(renderer.publish(ImGui::GetDrawData()->Textures).ok());
    auto layer = get(renderer.take());
    if (lighting)
      layer = layer.over(recipe.color);
    auto add = [&](auto feature) {
      recipe.definition.add(rd::requirement::required, [feature](const auto&) { return feature; });
    };
    add(layer);
    if (direct) {
      add(output.encode_surface(displays[index], tone, layer.color()));
    } else {
      auto encoded = get(encode->apply(layer.color()));
      add(encoded);
      add(download{encoded.color()});
    }
    auto runtime = get(recipe.definition.instantiate(d));
    auto built =
        get(runtime.build(d, {frame, 1, 1, pixels.width, pixels.height, lighting ? hdr : rgba}));
    rg::execution exec(std::move(built.plan));
    get(exec.begin(d));
    while (!get(exec.poll(d)))
      co_await next_tick();
    if (direct) {
      if (!(co_await output.present(window, d, exec, displays, index, ready_frames)))
        co_return;
      CAORS_PROFILE_FRAME_MARK();
      continue;
    }
    auto receipt = get(exec.submit(d));
    granit_examples::check_submit(receipt);
    check(receipt.download.has_value());
    auto image = completed(co_await std::move(*receipt.download));
    auto bytes = image.bytes.view();
    if (!output.readback(ready_frames, window.get(), bytes, orbit, model))
      co_return;
    CAORS_PROFILE_FRAME_MARK();
  }
}

struct loop {
  host& h;
  viewer::application app;
  bool quitting = false;
  loop(host& owner, caors::task<void> work) : h(owner), app(owner.root, std::move(work)) {}
  bool tick() {
    try {
      if (app.tick())
        return true;
    } catch (const stopped&) {
      if (!quitting)
        throw std::runtime_error("unexpected viewer cancellation");
      throw;
    }
    if (!quitting && !h.process_events()) {
      quitting = true;
      app.cancel();
    }
    return false;
  }
#if !CAORS_PLATFORM_WEB
  void drive() {
    while (!tick())
      if (!quitting)
        SDL_Delay(1);
  }
#endif
};

caors::string sample_path(bool helmet = false) {
#if CAORS_PLATFORM_WEB
  const char* base = "/";
#else
  const char* base = SDL_GetBasePath();
#endif
  check(base != nullptr);
  return caors::string(base) +
         (helmet ? "assets/FlightHelmet/glTF/FlightHelmet.gltf" : "assets/Suzanne/Suzanne.gltf");
}
} // namespace
