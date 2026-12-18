// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../common/orbit_camera.h"
#include "../common/shaders.h"
#include "model.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <caors/math/projection.h>
#include <caors/profiling/profiling.h>
#include <cmath>
#include <cstdio>
#include <granit/integrations/imgui/renderer.h>
#include <granit/integrations/sdl3/gpu_surface.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
#include <source_location>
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
void check(bool ok, std::source_location where = std::source_location::current()) {
  if (!ok)
    throw std::runtime_error("查看器操作失败，行号 " + std::to_string(where.line()));
}
template <class R>
auto get(R result, std::source_location where = std::source_location::current()) {
  check(result.ok(), where);
  return std::move(result).value();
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

struct stopped {};
struct host {
  gpu::instance root;
  granit_examples::orbit_camera orbit;
  float exposure{.45f}, light = 4;
  int drag = -1;
  void pump() {
    SDL_Event e;
    auto& io = ImGui::GetIO();
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_ESCAPE))
        throw stopped{};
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
    root.poll();
  }
  // 桌面宿主在请求等待期间仍处理退出和输入，录制回调不推进设备。
  template <class F> auto wait(F poll) {
    for (;;) {
      pump();
      auto value = poll();
      if (value)
        return get(std::move(*value));
      SDL_Delay(1);
    }
  }
  template <class F> void finish(F poll) {
    for (;;) {
      pump();
      if (get(poll()))
        return;
      SDL_Delay(1);
    }
  }
  ~host() {
    root.request_close();
    while (!root.close_status().drained()) {
      root.poll();
      SDL_Delay(1);
    }
  }
};
// 窗口由宿主持有，先排空 Surface，最后才允许 SDL 销毁窗口。
struct display {
  gpu::surface target;
  gpu::swapchain chain;
  gpu::swapchain_desc config;
  rd::post_filter encode;

  void settle(host& h) {
    while (chain.state() == gpu::target_state::reconfiguring) {
      h.pump();
      SDL_Delay(1);
    }
  }
  std::optional<gpu::acquired_image> acquire(host& h) {
    for (;;) {
      auto got = chain.try_acquire();
      if (got.failed()) {
        if (got.error().issue == gpu::acquire_issue::outdated)
          return std::nullopt;
        check(got.error().issue == gpu::acquire_issue::not_ready);
        h.pump();
        SDL_Delay(1);
        continue;
      }
      return get(std::move(got));
    }
  }
  bool show(host& h, gpu::device& d, rg::execution& exec, bool verify) {
    auto current = acquire(h);
    if (!current)
      return false;
    auto& image = *current;
    if (verify)
      check(exec.submit(d).failed());
    auto sent = get(exec.submit(d, image));
    while (sent.status == gpu::submit_status::rejected_reusable &&
           sent.issue == gpu::submit_issue::capacity) {
      h.pump();
      SDL_Delay(1);
      sent = get(exec.submit(d, image));
    }
    check(sent.status == gpu::submit_status::accepted && sent.observer && !sent.download);
    // 队列接纳后只重试呈现，绝不重放同一批命令。
    for (;;) {
      auto result = chain.present(image, sent.observer->point());
      if (result.disposition == gpu::present_disposition::retained &&
          result.error.code() == caors::make_error_code(caors::errc::pending)) {
        h.pump();
        SDL_Delay(1);
        continue;
      }
      if (result.state == gpu::target_state::outdated)
        return false;
      check(result.error.ok() && image.empty());
      if (verify)
        check(image.configuration().failed() && exec.submit(d, image).failed());
      return true;
    }
  }
};
rd::object upload(host& h, gpu::device& d, const gpu::shader_library& lib,
                  const viewer::part& part) {
  auto vertices = std::as_bytes(std::span(part.vertices));
  auto indices = std::as_bytes(std::span(part.indices));
  auto req = d.request_buffer({vertices.size() + indices.size(), gpu::buffer_usage::vertex |
                                                                     gpu::buffer_usage::index |
                                                                     gpu::buffer_usage::copy_dst});
  auto buffer = get(rd::geometry_buffer::adopt(d, h.wait([&] { return req.try_take(); })));
  auto batch = get(d.create_upload_batch());
  check(batch.upload_buffer(buffer.ref(), 0, vertices).ok());
  check(batch.upload_buffer(buffer.ref(), vertices.size(), indices).ok());
  auto cmd = get(std::move(batch).finish());
  auto sent = d.default_queue().submit(cmd);
  check(sent.status == gpu::submit_status::accepted);
  h.wait([&] { return sent.observer->status(); });
  rd::vertex_stream streams[] = {{buffer, 0, sizeof(viewer::vertex)}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                  {1, 0, 12, rd::vertex_format::float3}};
  auto count = static_cast<std::uint32_t>(part.indices.size());
  auto geo = get(rd::geometry::create(
      d, static_cast<std::uint32_t>(part.vertices.size()), streams, attrs,
      rd::index_stream{buffer, vertices.size(), count, rd::index_format::uint32}));
  rd::primitive parts[] = {{geo, 0, count, 0}};
  rd::object obj;
  obj.levels = {{0, get(rd::mesh::create(d, parts, 1))}};
  for (unsigned i = 0; i < 16; i++)
    obj.world[i / 4][i % 4] = part.world[i];
  obj.bounds = caors::math::sphere{{0, 0, 0}, 1.4f};
  using schema = rd::standard_surface;
  rd::material_instance mat(get(schema::create(lib, "unlit")));
  check(mat.set(schema::base_color, part.color).ok());
  check(mat.set(schema::emission_metallic, caors::vec4{0, 0, 0, part.metallic}).ok());
  check(mat.set(schema::surface_factors, caors::vec4{part.roughness, 1, 1, .5f}).ok());
  auto pending = get(mat.prepare(d));
  h.finish([&] { return pending.poll(d); });
  check(mat.publish(d, std::move(pending)).ok());
  obj.materials.push_back(get(mat.current(d)));
  return obj;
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
void run(host& h, window_owner& window, const std::vector<viewer::part>& parts, bool smoke,
         bool cancel, bool direct, SDL_Window* second) {
  namespace m = caors::math;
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
  std::vector<gpu::surface> surfaces;
  std::vector<gpu::surface_ref> targets;
  if (direct) {
    for (auto* w : {window.get(), second}) {
      if (!w)
        continue;
      surfaces.push_back(get(sdl::create_surface(h.root, w)));
      targets.push_back(surfaces.back().ref());
    }
  }
  auto opening = h.root.request_device({.required_surfaces = targets});
  if (cancel) {
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    check(SDL_PushEvent(&quit));
  }
  auto d = h.wait([&] { return opening.try_take(); });
  auto lib = granit_examples::library();
  std::vector<rd::object> objects;
  size_t triangles = 0;
  bool textures = false;
  for (auto& part : parts) {
    objects.push_back(upload(h, d, lib, part));
    triangles += part.indices.size() / 3;
    textures |= part.textures;
  }
  rd::scene scene(1);
  check(scene.replace({1, 0}, objects).ok());
  auto source = get(scene.publish());
  auto filter = [&](rd::post_effect effect, gpu::texture_format format = rgba) {
    auto request = get(rd::post_request::begin(d, lib, effect, format));
    return h.wait([&] { return request.try_take(d); });
  };
  auto tone = filter(rd::post_effect::tone_map);
  std::optional<rd::post_filter> encode;
  if (!direct)
    encode = filter(rd::post_effect::encode_srgb);
  std::vector<display> displays;
  for (auto& surface : surfaces) {
    auto caps = get(d.query_surface(surface.ref()));
    auto size = displays.empty() ? gpu::pixel_extent{width, height} : secondary_size;
    auto config = get(caps.recommend(size));
    auto request = d.request_swapchain(surface.ref(), config);
    auto chain = h.wait([&] { return request.try_take(); });
    auto actual = get(chain.configuration());
    displays.push_back({std::move(surface), std::move(chain), config,
                        filter(rd::post_effect::encode_srgb, actual.color.format)});
  }
  std::vector<caors::vec3> pixels(96, {.24f, .32f, .46f});
  std::fill_n(pixels.begin() + 32, 16, caors::vec3{1, .94f, .8f});
  rd::environment_request env(d, get(rd::environment_asset::bake(4, pixels, 64)));
  rd::environment_light lighting{h.wait([&] { return env.try_take(d); }), .7f};
  rd::shadow_cache caches[2];
  overlay panel(lib);
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
  Uint64 last = SDL_GetTicks();
  std::vector<std::byte> previous;
  for (unsigned frame = 1;; frame++) {
    h.pump();
    const unsigned index = second && frame % 2 == 0 ? 1u : 0u;
    auto& shadows = caches[index];
    gpu::pixel_extent pixels{width, height};
    if (direct) {
      auto& out = displays[index];
      out.settle(h);
      if (!second && (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_MINIMIZED)) {
        SDL_Delay(16);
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
      ImGui::TextUnformatted(textures ? "PBR factors / maps omitted" : "PBR factors");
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
    rd::shadow_camera camera;
    auto viewpoint = orbit;
    if (index)
      viewpoint.yaw += .8f;
    camera.forward = -viewpoint.direction();
    camera.eye = orbit.target - camera.forward * orbit.distance;
    camera.aspect = float(pixels.width) / pixels.height;
    camera.near_distance = orbit.radius * .05f;
    camera.far_distance = orbit.distance + orbit.radius * 2.1f;
    camera.vertical_fov = orbit.fov;
    auto projection = m::perspective_rh_zo(camera.vertical_fov, camera.aspect, camera.near_distance,
                                           camera.far_distance);
    // 非对称视锥给面板留空，阴影视锥保守覆盖移轴后的左右边界。
    projection[2][0] = -.23f;
    camera.aspect *= 1.23f;
    auto vp = projection * m::look_at_rh(camera.eye, orbit.target, camera.up);
    m::mat4_t<float> inv{};
    check(m::try_inverse(vp, inv));
    rd::view view;
    auto bounds = m::extract_frustum<m::clip_depth::zero_to_one>(vp);
    check(view.consume(source, bounds, camera.eye).ok());
    auto list = get(rd::draw_list::collect(d, view));
    rd::directional_light sun{{.5f, -.8f, -1}, h.light};
    rd::light lights[] = {sun};
    auto sun_light = get(rd::forward_lighting::pack(camera.eye, lights));
    auto plan = get(rd::shadow_plan::directional(
        source, camera, sun, {.resolution = 1024, .cascade_count = 1, .depth_bias = .004f}));
    get(shadows.begin(d, plan, lib));
    auto maps = h.wait([&] { return shadows.poll(d); });
    auto opaque = get(rd::opaque_request::begin_environment_scene(d, list, hdr, sun_light, vp, lib,
                                                                  lighting, &maps));
    auto sky = get(rd::opaque_request::begin_sky(d, hdr, inv, lib, lighting));
    auto background = h.wait([&] { return sky.try_take(d); });
    auto scene_pass = get(h.wait([&] { return opaque.try_take(d); }).with_sky(d, background));
    auto recipe = get(rd::forward_recipe::compose(scene_pass, tone, {0, h.exposure}));
    h.finish([&] { return renderer.advance(d); });
    check(renderer.publish(ImGui::GetDrawData()->Textures).ok());
    auto layer = get(renderer.take()).over(recipe.color);
    auto add = [&](auto feature) {
      recipe.definition.add(rd::requirement::required, [feature](const auto&) { return feature; });
    };
    add(layer);
    if (direct) {
      check(!second || tone.to_surface(layer.color()).failed());
      add(get(displays[index].encode.to_surface(layer.color())));
    } else {
      auto output = get(encode->apply(layer.color()));
      add(output);
      add(download{output.color()});
    }
    auto runtime = get(recipe.definition.instantiate(d));
    auto built = get(runtime.build(d, {frame, 1, 1, pixels.width, pixels.height, hdr}));
    rg::execution exec(std::move(built.plan));
    check(exec.begin(d).ok());
    h.finish([&] { return exec.poll(d); });
    if (direct) {
      auto& out = displays[index];
      if (second && frame == 1) {
        // 错误目标不得消耗图或取得资格，取消后旧图像也不可重试。
        auto wrong = displays[1].acquire(h);
        check(wrong.has_value());
        auto mismatch = exec.submit(d, *wrong);
        check(mismatch.failed() && mismatch.error() == rg::issue::incompatible_resource &&
              !wrong->empty());
        wrong->cancel();
        auto stale = exec.submit(d, *wrong);
        check(stale.failed() && stale.error() == rg::issue::expired_resource);
      }
      if (!out.show(h, d, exec, second != nullptr)) {
        check(!second);
        check(out.chain.request_reconfigure(out.config).ok());
        continue;
      }
      CAORS_PROFILE_FRAME_MARK();
      if (second) {
        auto& left = displays.front();
        if (frame == 1) {
          auto pause = left.config;
          pause.pixels = {};
          check(left.chain.request_reconfigure(pause).ok());
          left.settle(h);
          check(left.chain.state() == gpu::target_state::paused);
        } else if (frame == 2) {
          check(left.chain.request_reconfigure(left.config).ok());
        } else if (frame == 3) {
          left.target.request_close();
          while (!left.target.close_status().drained()) {
            h.pump();
            SDL_Delay(1);
          }
          check(left.chain.close_status().drained() && left.target.close_status().error().ok());
          window.reset();
        } else {
          std::puts("viewer-dual-present-ok");
          return;
        }
      }
      continue;
    }
    auto receipt = get(exec.submit(d));
    check(receipt.status == gpu::submit_status::accepted && receipt.download);
    auto image = h.wait([&] { return receipt.download->status(); });
    auto bytes = image.bytes.view();
    check(bytes.size() == width * height * 4);
    auto* surface = SDL_GetWindowSurface(window.get());
    check(surface && surface->w == width && surface->h == height);
    check(SDL_ConvertPixels(width, height, SDL_PIXELFORMAT_RGBA32, bytes.data(), width * 4,
                            surface->format, surface->pixels, surface->pitch));
    check(SDL_UpdateWindowSurface(window.get()));
    CAORS_PROFILE_FRAME_MARK();
    if (smoke) {
      auto drag = [&](Uint8 button, float x, float y) {
        SDL_Event event{};
        event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        event.button.button = button;
        event.button.down = true;
        event.button.x = 480;
        event.button.y = 250;
        check(SDL_PushEvent(&event));
        SDL_Event motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        motion.motion.x = 480 + x;
        motion.motion.y = 250 + y;
        motion.motion.xrel = x;
        motion.motion.yrel = y;
        check(SDL_PushEvent(&motion));
        event.type = SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.down = false;
        check(SDL_PushEvent(&event));
      };
      if (frame > 1) {
        size_t changed = 0;
        for (unsigned y = 80; y < height - 80; ++y)
          for (unsigned x = 260; x < width - 120; ++x) {
            auto i = 4 * (y * width + x);
            if (bytes[i] != previous[i])
              ++changed;
          }
        check(changed > 1000);
      }
      previous.assign(bytes.begin(), bytes.end());
      if (frame == 1) {
        check(SDL_SavePNG(surface, "viewer.png"));
        drag(SDL_BUTTON_LEFT, 0, 80);
      } else if (frame == 2) {
        check(orbit.pitch > .45f && orbit.yaw == orbit.home_yaw);
        check(SDL_SavePNG(surface, "viewer-pitch.png"));
        drag(SDL_BUTTON_RIGHT, 80, 0);
      } else if (frame == 3) {
        check(orbit.yaw < 0);
        drag(SDL_BUTTON_MIDDLE, 45, 15);
      } else if (frame == 4) {
        check(m::dot(orbit.target, orbit.target) > 0);
        SDL_Event wheel{};
        wheel.type = SDL_EVENT_MOUSE_WHEEL;
        wheel.wheel.y = 3;
        check(SDL_PushEvent(&wheel));
      } else if (frame == 5) {
        check(orbit.distance < orbit.home_distance);
        SDL_Event key{};
        key.type = SDL_EVENT_KEY_DOWN;
        key.key.key = SDLK_HOME;
        check(SDL_PushEvent(&key));
      } else {
        check(orbit.pitch == 0 && orbit.yaw == orbit.home_yaw &&
              orbit.distance == orbit.home_distance && m::dot(orbit.target, orbit.target) == 0);
        std::puts("viewer-pixels-ok");
        return;
      }
    }
  }
}
} // namespace
int main(int argc, char** argv) {
  try {
    std::string_view mode = argc > 1 ? argv[1] : "";
    if (mode == "--camera-check") {
      granit_examples::orbit_camera camera;
      camera.radius = 1;
      camera.focus(1.5f);
      float initial = camera.distance;
      camera.orbit(120, 100000, height);
      check(camera.pitch == camera.limit);
      camera.pan(10000, 10000, height);
      check(std::abs(caors::math::dot(camera.target, camera.target) - 1) < .001f);
      camera.zoom(10000);
      check(camera.distance == camera.nearest());
      camera.zoom(-10000);
      check(camera.distance == camera.farthest());
      camera.focus(.5f);
      check(camera.distance > initial && caors::math::dot(camera.target, camera.target) == 0);
      camera.orbit(-120, -100000, height);
      check(camera.pitch == -camera.limit);
      camera.reset();
      check(camera.pitch == camera.limit && camera.yaw == camera.home_yaw &&
            camera.distance == camera.home_distance);
      return 0;
    }
    bool dual = mode == "--present-smoke";
    bool cancel = mode == "--cancel";
    bool smoke = mode == "--smoke" || cancel;
    std::string path;
    if (argc == 1 || smoke || dual || mode == "--check") {
      const char* base = SDL_GetBasePath();
      check(base != nullptr);
      path = std::string(base) + "assets/Suzanne/Suzanne.gltf";
    } else {
      path = argv[1];
    }
    auto parts = viewer::load(path.c_str());
    if (mode == "--check") {
      check(parts.size() == 1 && parts.front().indices.size() == 11808 && parts.front().textures);
      return 0;
    }
    check(SDL_Init(SDL_INIT_VIDEO));
    window_owner window(SDL_CreateWindow("Granit", width, height, smoke ? SDL_WINDOW_HIDDEN : 0),
                        SDL_DestroyWindow);
    check(window != nullptr);
    window_owner second(
        dual ? SDL_CreateWindow("Granit View 2", secondary_size.width, secondary_size.height, 0)
             : nullptr,
        SDL_DestroyWindow);
    check(!dual || second);
    auto kind = sdl::presentation_source();
    bool direct = !smoke && kind.ok();
    check(!dual || direct);
    ImGui::CreateContext();
    try {
      gpu::instance_desc desc;
      if (direct)
        desc.presentation_sources = std::span(&kind.value(), 1);
      host h{get(gpu::create_instance(desc))};
      run(h, window, parts, smoke, cancel, direct, second.get());
      check(!cancel);
    } catch (const stopped&) {
      if ((smoke && !cancel) || dual) {
        ImGui::DestroyContext();
        throw std::runtime_error("冒烟测试未完成");
      }
    } catch (...) {
      ImGui::DestroyContext();
      throw;
    }
    ImGui::DestroyContext();
    second.reset();
    window.reset();
    SDL_Quit();
    return 0;
  } catch (const std::exception& error) {
    std::fprintf(stderr, "%s\n", error.what());
    SDL_Quit();
    return 1;
  }
}
