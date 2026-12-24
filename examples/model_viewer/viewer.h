// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/desktop_wait.h"
#include "../common/orbit_camera.h"
#include "application.h"
#include "model.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/platform/detection.h>
#include <caors/profiling/profiling.h>
#include <cmath>
#include <cstdio>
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

template <class T, class E>
T completed(gpu::await_result<T, E> result,
            std::source_location where = std::source_location::current()) {
  if (!result) {
    if (auto* failure = std::get_if<caors::operation_failure>(&result.error());
        failure && failure->code == caors::operation_errc::cancelled)
      throw stopped{};
    std::visit([&](const auto& error) { granit_examples::fail(error, where); }, result.error());
  }
  return std::move(result).value();
}

// 上层请求仍由调用方持有，每次推进只检查一次。
template <class Op>
auto take(Op& request, gpu::device& d, std::source_location where = std::source_location::current())
    -> caors::task<typename decltype(request.try_take(d))::value_type::value_type> {
  for (;;) {
    if (auto result = request.try_take(d))
      co_return get(std::move(*result), where);
    co_await next_tick();
  }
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
          orbit.focus(float(width) / height);
      }
      if (e.type == SDL_EVENT_MOUSE_MOTION) {
        io.AddMousePosEvent(e.motion.x, e.motion.y);
        if (drag == 2)
          orbit.pan(e.motion.xrel, e.motion.yrel, height);
        else if (drag >= 0)
          orbit.orbit(e.motion.xrel, e.motion.yrel, height);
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
// 同一张 ORM 图像可供多个槽或材质复用。颜色和数据视图必须分开。
struct textures {
  struct entry {
    const viewer::image* source;
    bool color;
    gpu::texture texture;
    gpu::texture_view view;
  };
  caors::vector<entry> entries;
  gpu::sampler sampler;
  rd::surface_defaults defaults{};

  caors::task<gpu::texture_view_ref> add(gpu::device& d, const viewer::image* source, bool color,
                                         std::array<unsigned char, 4> fallback = {}) {
    auto w = 1u, h = 1u;
    std::optional<viewer::pixels> decoded;
    if (source) {
      for (auto& e : entries)
        if (e.source == source && e.color == color)
          co_return e.view.ref();
      co_await next_tick();
      decoded.emplace(viewer::decode(*source));
      w = decoded->width;
      h = decoded->height;
    }
    auto usage = gpu::texture_usage::sampled | gpu::texture_usage::copy_dst;
    auto texture = completed(co_await d.request_texture(
        {w, h, 1, 1, color ? gpu::texture_format::rgba8_unorm_srgb : rgba, usage}));
    auto batch = get(d.create_upload_batch());
    auto pixels = std::span(decoded ? decoded->data.get() : fallback.data(), size_t(w) * h * 4);
    check(batch.upload_texture(texture.ref(), {0, 0, 0, 0, w, h}, {}, std::as_bytes(pixels)).ok());
    auto commands = get(std::move(batch).finish());
    auto sent = d.default_queue().submit(commands);
    while (sent.retry_after_poll()) {
      co_await next_tick();
      sent = d.default_queue().submit(commands);
    }
    granit_examples::check_submit(sent);
    completed(co_await std::move(*sent.observer));
    auto view = completed(co_await d.request_texture_view(texture.ref()));
    entries.push_back({source, color, std::move(texture), std::move(view)});
    co_return entries.back().view.ref();
  }

  caors::task<rd::surface_maps> prepare(gpu::device& d, const viewer::maps& maps) {
    if (sampler.empty()) {
      constexpr auto filter = gpu::filter_mode::linear;
      constexpr auto wrap = gpu::address_mode::repeat;
      sampler = completed(co_await d.request_sampler({filter, filter, filter, wrap, wrap}));
      defaults.sampler = sampler.ref();
    }
    if (!maps.base_only() && defaults.white == gpu::texture_view_ref{}) {
      defaults.white = co_await add(d, nullptr, false, {255, 255, 255, 255});
      defaults.flat_normal = co_await add(d, nullptr, false, {128, 128, 255, 255});
    }
    rd::surface_maps result;
    auto bind = [&](const auto& src, auto& dst, bool color = false) -> caors::task<void> {
      if (src) {
        auto view = co_await add(d, src.get(), color);
        dst = rd::surface_map{view, sampler.ref()};
      }
    };
    co_await bind(maps.base, result.base_color, true);
    co_await bind(maps.metal, result.metallic_roughness);
    co_await bind(maps.normal, result.normal);
    co_await bind(maps.occlusion, result.occlusion);
    co_await bind(maps.emission, result.emission, true);
    co_return result;
  }
};
caors::task<rd::object> upload(textures& cache, gpu::device& d, const gpu::shader_library& lib,
                               const viewer::part& part) {
  rd::vertex_data streams[] = {{std::as_bytes(std::span(part.vertices)), sizeof(viewer::vertex)}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                  {1, 0, 12, rd::vertex_format::float3},
                                  {2, 0, 24, rd::vertex_format::float2},
                                  {3, 0, 32, rd::vertex_format::float4}};
  check(part.vertices.size() <= UINT32_MAX);
  rd::index_data indices{std::as_bytes(std::span(part.indices)), rd::index_format::uint32};
  using schema = rd::standard_surface;
  auto inputs = part.textures.base_only() ? rd::forward_inputs::textured
                : part.textures           ? rd::forward_inputs::mapped
                                          : rd::forward_inputs::basic;
  rd::material_instance mat(get(schema::create(lib, inputs)));
  auto count = inputs == rd::forward_inputs::basic      ? 2u
               : inputs == rd::forward_inputs::textured ? 3u
                                                        : 4u;
  auto request =
      get(rd::geometry_upload_request::begin(d, {static_cast<std::uint32_t>(part.vertices.size()),
                                                 streams, std::span(attrs).first(count), indices}));
  auto geo = completed(co_await rd::await_geometry(d, std::move(request)));
  rd::object obj;
  obj.levels = {{0, get(rd::mesh::create(d, geo))}};
  for (unsigned i = 0; i < 16; i++)
    obj.world[i / 4][i % 4] = part.world[i];
  obj.bounds = caors::math::sphere{{0, 0, 0}, 1.4f};
  rd::surface_values values{part.color,     part.emission,  part.metallic,
                            part.roughness, part.occlusion, part.normal_scale};
  if (part.textures) {
    auto maps = co_await cache.prepare(d, part.textures);
    check(schema::apply(d, mat, values, maps).ok());
  } else
    check(schema::apply(mat, values).ok());
  auto pending = get(part.textures ? schema::prepare(d, mat, cache.defaults) : mat.prepare(d));
  for (;;) {
    if (auto result = mat.try_publish(d, pending)) {
      obj.materials.push_back(get(std::move(*result)));
      break;
    }
    co_await next_tick();
  }
  co_return obj;
}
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
  check(bytes.size() == width * height * 4);
  auto* surface = SDL_GetWindowSurface(window);
  check(surface && surface->w == width && surface->h == height);
  check(SDL_ConvertPixels(width, height, SDL_PIXELFORMAT_RGBA32, bytes.data(), width * 4,
                          surface->format, surface->pixels, surface->pitch));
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

caors::task<void> render_scene(host& h, window_owner& window,
                               const caors::vector<viewer::part>& parts, bool direct, auto& output,
                               SDL_Window* second = nullptr) {
  auto& orbit = h.orbit;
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
  orbit.focus(float(width) / height);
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
  caors::vector<rd::object> objects;
  size_t triangles = 0;
  textures cache;
  bool mapped = false;
  for (auto& part : parts) {
    char label[96];
    std::snprintf(label, sizeof(label), "Granit · 正在准备网格和材质 %zu/%zu", objects.size() + 1,
                  parts.size());
    progress(label);
    objects.push_back(co_await upload(cache, d, lib, part));
    triangles += part.indices.size() / 3;
    mapped |= bool(part.textures);
  }
  progress("Granit · 正在准备光照和首帧");
  auto source = get(rd::snapshot::create(objects));
  auto filter = [&](rd::post_effect effect,
                    gpu::texture_format format = rgba) -> caors::task<rd::post_filter> {
    auto request = get(rd::post_request::begin(d, lib, effect, format));
    co_return co_await take(request, d);
  };
  auto tone = co_await filter(rd::post_effect::tone_map);
  std::optional<rd::post_filter> encode;
  if (!direct)
    encode = co_await filter(rd::post_effect::encode_srgb);
  caors::vector<display> displays;
  for (auto& surface : surfaces) {
    auto caps = get(d.query_surface(surface.ref()));
    auto size = displays.empty() ? gpu::pixel_extent{width, height} : secondary_size;
    auto config = get(caps.recommend(size));
    auto request = d.request_swapchain(surface.ref(), config);
    auto chain = completed(co_await std::move(request));
    auto actual = get(chain.configuration());
    auto output_filter = co_await filter(rd::post_effect::encode_srgb, actual.color.format);
    displays.push_back({std::move(surface), std::move(chain), config, std::move(output_filter)});
  }
  rd::environment_request env(d, environment(h.environment));
  rd::environment_light lighting{co_await take(env, d), .7f};
  auto forward = get(rd::forward_renderer::create(d, lib, tone, lighting));
  rd::forward_view_state views[2];
  overlay panel(lib);
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
  Uint64 last = SDL_GetTicks();
  for (unsigned frame = 1;; frame++) {
    co_await next_tick();
    const unsigned index = second && frame % 2 == 0 ? 1u : 0u;
    auto& state = views[index];
    gpu::pixel_extent pixels{width, height};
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
    CAORS_PROFILE_SCOPE("viewer.render");
    io.DisplaySize = {float(pixels.width), float(pixels.height)};
    auto now = SDL_GetTicks();
    io.DeltaTime = std::max(.001f, float(now - last) / 1000);
    last = now;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({12, 12}, ImGuiCond_Once);
    ImGui::SetNextWindowSize({226, 274}, ImGuiCond_Once);
    if (ImGui::Begin("Granit / Forward PBR")) {
      ImGui::Text("%zu triangles", triangles);
      ImGui::TextUnformatted(mapped ? "PBR / textured" : "PBR factors");
      ImGui::SliderFloat("Sun", &h.light, 0, 10);
      ImGui::SliderFloat("EV", &h.exposure, -3, 3);
      ImGui::SliderAngle("Yaw", &orbit.yaw, -180, 180);
      ImGui::SliderAngle("Pitch", &orbit.pitch, -89.4f, 89.4f);
      ImGui::SliderFloat("Distance", &orbit.distance, orbit.nearest(), orbit.farthest());
      if (ImGui::Button("Fit (F)"))
        orbit.focus(float(width) / height);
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
    check(view.consume(source, camera, pixels).ok());
    check(forward
              .begin(d, state,
                     {.scene_view = view,
                      .sun = {{.5f, -.8f, -1}, h.light},
                      .shadows = {.resolution = 1024, .cascade_count = 1, .depth_bias = .004f},
                      .exposure = {0, h.exposure}})
              .ok());
    auto recipe = co_await take(state, d);
    while (!get(renderer.advance(d)))
      co_await next_tick();
    check(renderer.publish(ImGui::GetDrawData()->Textures).ok());
    auto layer = get(renderer.take()).over(recipe.color);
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
    auto built = get(runtime.build(d, {frame, 1, 1, pixels.width, pixels.height, hdr}));
    rg::execution exec(std::move(built.plan));
    get(exec.begin(d));
    while (!get(exec.poll(d)))
      co_await next_tick();
    if (direct) {
      if (!(co_await output.present(window, d, exec, displays, index, frame)))
        co_return;
      CAORS_PROFILE_FRAME_MARK();
      continue;
    }
    auto receipt = get(exec.submit(d));
    granit_examples::check_submit(receipt);
    check(receipt.download.has_value());
    auto image = completed(co_await std::move(*receipt.download));
    auto bytes = image.bytes.view();
    if (!output.readback(frame, window.get(), bytes, orbit))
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
