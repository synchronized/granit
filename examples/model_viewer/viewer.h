// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../common/application.h"
#include "../common/check.h"
#include "../common/orbit_camera.h"
#include "decode_job.h"
#include "frame_timing.h"
#include "model.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/profiling/profiling.h>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <granit/integrations/caors/geometry_async.h>
#include <granit/integrations/caors/standard_async.h>
#include <granit/integrations/caors/texture_async.h>
#include <granit/integrations/imgui/renderer.h>
#include <granit/integrations/sdl3/gpu_surface.h>
#include <granit/rendering/geometry_upload.h>
#include <granit/standard/forward/forward.h>
#include <granit/standard/material/surface.h>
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
using granit_examples::completed;
using granit_examples::get;
using granit_examples::next_tick;
using granit_examples::stopped;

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
  bool profile = false;
  viewer::frame_timing timing{};
  gpu::pixel_extent extent{width, height};
  float aspect() const { return float(extent.width) / extent.height; }
  int drag = -1;
  unsigned orbit_events{};
  examples::io::reader files{};
  viewer::decode_backend worker{};
  std::optional<viewer::decode_job> decoder{};
  bool process_event(const SDL_Event& e) {
    auto& io = ImGui::GetIO();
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
      else if (drag >= 0) {
        orbit.orbit(e.motion.xrel, e.motion.yrel, extent.height);
        if (timing.enabled)
          ++orbit_events;
      }
    }
    if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_BUTTON_UP) {
      int button = e.button.button == SDL_BUTTON_LEFT     ? 0
                   : e.button.button == SDL_BUTTON_RIGHT  ? 1
                   : e.button.button == SDL_BUTTON_MIDDLE ? 2
                                                          : -1;
      if (button < 0)
        return true;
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
    return true;
  }
};
// 窗口由宿主持有，先排空 Surface，最后才允许 SDL 销毁窗口。
struct display {
  gpu::surface target;
  gpu::swapchain chain;
  gpu::swapchain_desc config;
  rd::post_filter encode;
  std::optional<gpu::completion_point> submitted{};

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
    submitted = sent.observer->point();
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
      caors::vector<gpu::borrowed_texture_upload_source> sources;
      auto shape = base;
      for (unsigned level = 0; level < levels; ++level) {
        auto data = level ? tail : pixels;
        check(shape.size() <= data.size());
        sources.push_back({level, 0, {}, data.first(shape.size())});
        if (level)
          tail = tail.subspan(shape.size());
        shape = shape.next();
      }
      // 外层协程持有解码结果至本请求结束，避免复制整条 mip 链。
      auto upload = get(gpu::texture_upload_request::begin_borrowed(
          d, {base.width, base.height, 1, levels, format, flags}, sources));
      auto texture = completed(co_await std::move(upload));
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
caors::task<rd::object> upload(gpu::device& d, const viewer::part& part) {
  rd::vertex_data streams[] = {{part.mesh.vertices, sizeof(viewer::vertex)},
                               {part.mesh.uv1, sizeof(std::array<float, 2>)}};
  rd::vertex_attribute attrs[] = {{0, 0, 0, rd::vertex_format::float3},
                                  {1, 0, 12, rd::vertex_format::float3},
                                  {2, 0, 24, rd::vertex_format::float2},
                                  {3, 0, 32, rd::vertex_format::float4},
                                  {}};
  check(part.mesh.vertex_count() <= UINT32_MAX);
  rd::index_data indices{part.mesh.indices, rd::index_format::uint32};
  auto inputs = part.inputs();
  auto count = inputs == rd::forward_inputs::basic    ? 2u
               : inputs == rd::forward_inputs::mapped ? 4u
                                                      : 3u;
  if (!part.mesh.uv1.empty())
    attrs[count++] = {4, 1, 0, rd::vertex_format::float2};
  auto request = get(rd::geometry_upload_request::begin(
      d, {static_cast<std::uint32_t>(part.mesh.vertex_count()),
          std::span(streams).first(part.mesh.uv1.empty() ? 1u : 2u), std::span(attrs).first(count),
          indices}));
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
  rd::surface_values values{part.color,     part.emission,     part.metallic, part.roughness,
                            part.occlusion, part.normal_scale, part.cutoff};
  const rd::surface_options options{part.alpha, part.sides, part.uv};
  if (part.textures) {
    auto maps = cache.available(part.textures);
    if (part.textures.emission && !maps.emission)
      values.emission = {};
    check(schema::apply_full(d, mat, values, maps, options).ok());
  } else
    check(schema::apply_full(mat, values, options).ok());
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
  examples::io::reader& files;
  viewer::decode_backend& worker;
  std::optional<viewer::decode_job>& decoder;
  size_t triangles{}, total{}, loaded{}, failed{};
  size_t processed() const { return loaded + failed; }
  std::uint64_t mip_us{};

  explicit model_stream(host& h) : files(h.files), worker(h.worker), decoder(h.decoder) {
    get(world.replace({1, 0}, {}));
    source = get(world.publish());
  }

  void initialize(const caors::vector<viewer::part>& parts, granit_examples::orbit_camera& orbit,
                  float aspect) {
    orbit.radius = 0;
    // 加载器已将整个场景居中。按变换后的顶点计算实际包围球。
    for (auto& part : parts) {
      const auto& a = part.world;
      const auto count = part.mesh.vertex_count();
      const auto* bytes = part.mesh.vertices.data();
      for (std::size_t j = 0; j < count; ++j) {
        float p[3];
        std::memcpy(p, bytes + j * sizeof(viewer::vertex) + offsetof(viewer::vertex, position),
                    sizeof(p));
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

  void draw_status(bool sky, double fps) const {
    ImGui::Text("%zu triangles", triangles);
    ImGui::SameLine();
    if (fps > 0)
      ImGui::Text("%.1f FPS", fps);
    else
      ImGui::TextUnformatted("-- FPS");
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
  caors::task<void> advance(caors::vector<viewer::part>& parts, gpu::device& d,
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
      materials.emplace_back(get(rd::standard_surface::create(lib, part.inputs())));
      co_await publish(cache, d, part, materials.back(), objects.back());
      rd::change add{rd::operation::create, {}, objects.back()};
      ids.push_back(get(world.apply(next, {&add, 1})).front());
      triangles += part.mesh.index_count() / 3;
      part.mesh = {};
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
    }
    if (objects.size() == total && processed() < queue.size()) {
      if (!decoder)
        decoder.emplace(files, worker);
      decoder->start(queue[processed()].src, queue[processed()].mip_mask);
    } else
      decoder.reset();
  }
};

// 仅在模型完整发布后使用。每个视图独立保存，设备、环境和阴影配置在会话期间固定。
struct scene_key {
  rd::sync_point revision;
  rd::viewport viewport;
  float yaw, pitch, distance, radius, x, y, z, light, exposure;
  bool operator==(const scene_key&) const = default;
};

struct overlay {
  ui::renderer renderer;
  explicit overlay(gpu::shader_library lib)
      : renderer(lib, rgba, {.uploads = gpu::upload_policy::queued}) {}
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
  auto progress = [&](const char* message) { output.progress(window.get(), message); };
  progress("Granit · 正在初始化设备");
  auto opening = h.root.request_device({.required_surfaces = targets});
  auto d = completed(co_await std::move(opening));
  auto lib = get(gpu::shader_library::load_archive(standard_shaders::archive()));
  model_stream model(h);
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
  std::optional<viewer::model_request> loading;
  bool baking = false;
  // 工厂只在 instantiate 时读取当帧图层和输出，图命令持有各自的快照。
  std::optional<rd::canvas_layer> layer;
  std::optional<rd::surface_pass> surface_output;
  std::optional<rd::post_pass> encoded;
  struct scene_cache {
    std::optional<scene_key> key;
    rd::forward_recipe recipe;
  } scenes[2];
  std::optional<gpu::completion_point> previous;
  auto queue = d.default_queue();
  std::optional<rg::execution> executions[2];
  unsigned frame = 0, ready_frames = 0, profiled = 0;
  std::optional<gpu::completion_point> last_profile;
  for (;;) {
    co_await next_tick();
    const unsigned index = second && ready_frames % 2 ? 1u : 0u;
    auto& state = views[index];
    gpu::pixel_extent pixels = h.extent;
    if (direct) {
      auto& out = displays[index];
      if (previous && get(queue.reached(*previous)))
        previous.reset();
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
      if (frame == 1 && h.environment)
        h.files.read_all_async(h.environment, viewer::file_limit);
      if (!baking && !h.worker.starting()) {
        auto hdr_bytes = h.files.try_take();
        if (!h.environment || hdr_bytes) {
          caors::byte_buffer input;
          if (hdr_bytes) {
            if (!*hdr_bytes || (**hdr_bytes).size() < 2)
              throw std::runtime_error("无法读取 HDR 环境图");
            input = std::move(**hdr_bytes);
          } else {
            constexpr std::array<std::byte, 1> generated{};
            input.append(generated);
          }
          h.worker.compute<viewer_decoder::bake>(input);
          baking = true;
        }
      }
      if (auto result = h.worker.result()) {
        rd::environment_request env(
            d, get(rd::environment_asset::load(viewer::decode_backend::payload(*result))));
        lighting.emplace(rd::environment_light{completed(co_await std::move(env)), .7f});
        forward.emplace(get(rd::forward_renderer::create(d, lib, tone, *lighting)));
        progress("Granit · 正在加载模型");
        if (path)
          loading.emplace(h.files, h.worker, path);
      }
    } else if (lighting && !model.ready()) {
      if (loading) {
        if (auto result = loading->poll()) {
          parts = std::move(*result);
          loading.reset();
        }
      }
      if (!loading) {
        if (model.objects.empty()) {
          check(!parts.empty());
          model.initialize(parts, orbit, h.aspect());
        }
        const bool geometry = model.objects.size() < parts.size();
        co_await model.advance(parts, d, lib);
        if (!geometry && model.ready())
          output.textures_ready(model.mip_us);
        if (geometry && model.objects.size() == parts.size() && !model.loaded &&
            !model.queue.empty())
          progress("Granit · 正在加载贴图");
      }
    }
    const bool ready = model.ready();
    ++frame;
    if (ready)
      ++ready_frames;
    // 首次完整呈现后开始采集，只读取已发布的结果，不等待当前帧。
    if (h.profile && ready_frames == 2) {
      if (!d.profiling_capabilities().render || d.start_profiling({true, false, false}).failed()) {
        std::puts("gpu-profile unavailable");
        h.profile = false;
      }
    }
    if (h.profile && ready_frames > 2) {
      gpu::profile_sample samples[16];
      gpu::profile_batch batch;
      do {
        batch = d.collect_profiles(samples);
        for (std::size_t i = 0; i < batch.count; ++i) {
          const auto& sample = samples[i];
          if (sample.submission != last_profile) {
            last_profile = sample.submission;
            ++profiled;
          }
          std::printf("gpu-pass %u %lld %s\n", profiled,
                      sample.duration ? static_cast<long long>(sample.duration->count()) : -1LL,
                      sample.name.data());
        }
      } while (batch.has_more);
    }
    h.timing.enter(viewer::frame_timing::ui);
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
      model.draw_status(bool(lighting), output.rate.fps);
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
    auto viewpoint = orbit;
    // 对照宿主派发的拖动次数，区分本帧已采纳的移动和准备期间到达的新输入。
    if (h.timing.enabled && h.orbit_events)
      std::printf("cpu-orbit %u\n", h.orbit_events);
    if (index)
      viewpoint.yaw += .8f;
    auto& scene = scenes[index];
    const scene_key key{model.source->applied(),
                        {pixels.width, pixels.height},
                        viewpoint.yaw,
                        viewpoint.pitch,
                        viewpoint.distance,
                        viewpoint.radius,
                        viewpoint.target[0],
                        viewpoint.target[1],
                        viewpoint.target[2],
                        h.light,
                        h.exposure};
    h.timing.enter(viewer::frame_timing::forward);
    if (!ready || scene.key != key) {
      rd::camera camera;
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
        auto sky =
            get(rd::opaque_request::begin_sky(d, hdr, view.inverse_view_projection(), lib,
                                              *lighting, {.uploads = gpu::upload_policy::queued}));
        auto background = completed(co_await std::move(sky));
        recipe = get(rd::forward_recipe::compose(background, tone, {0, h.exposure}));
      } else if (forward) {
        check(forward
                  ->begin(d, state,
                          {.scene_view = view,
                           .sun = {{.5f, -.8f, -1}, h.light},
                           .shadows = {.resolution = 1024, .cascade_count = 1, .depth_bias = .004f},
                           .exposure = {0, h.exposure},
                           .uploads = gpu::upload_policy::queued})
                  .ok());
        // 图层和场景准备互不依赖。两边同时等待时，在同一轮推进，先完成的一边只取一次。
        bool scene_ready = false;
        while (!get(renderer.advance(d))) {
          if (auto result = state.try_take(d)) {
            recipe = get(std::move(*result));
            scene_ready = true;
            break;
          }
          co_await next_tick();
        }
        if (!scene_ready)
          recipe = completed(co_await state.wait());
      }
      auto add = [&](auto& feature) {
        recipe.definition.add(rd::requirement::required,
                              [&feature](const auto&) { return *feature; });
      };
      add(layer);
      if (direct)
        add(surface_output);
      else {
        add(encoded);
        recipe.definition.add(rd::requirement::required,
                              [&encoded](const auto&) { return download{encoded->color()}; });
      }
      scene.recipe = std::move(recipe);
      scene.key = ready ? std::optional{key} : std::nullopt;
    }
    while (!get(renderer.advance(d)))
      co_await next_tick();
    h.timing.enter(viewer::frame_timing::graph);
    check(renderer.publish(ImGui::GetDrawData()->Textures).ok());
    layer = get(renderer.take());
    if (lighting)
      layer = layer->over(scene.recipe.color);
    if (direct)
      surface_output = output.encode_surface(displays[index], tone, layer->color());
    else
      encoded = get(encode->apply(layer->color()));
    auto runtime = get(scene.recipe.definition.instantiate(d));
    layer.reset();
    surface_output.reset();
    encoded.reset();
    auto built =
        get(runtime.build(d, {frame, 1, 1, pixels.width, pixels.height, lighting ? hdr : rgba}));
    h.timing.enter(viewer::frame_timing::resources);
    auto& slot = executions[index];
    if (slot)
      slot->replace_plan(std::move(built.plan));
    else
      slot.emplace(std::move(built.plan));
    auto& exec = *slot;
    get(exec.begin(d));
    while (!get(exec.poll(d)))
      co_await next_tick();
    h.timing.enter(viewer::frame_timing::present);
    if (direct) {
      auto& submitted = displays[index].submitted;
      submitted.reset();
      const bool more = co_await output.present(window, d, exec, displays, index, ready_frames);
      // 呈现仅确认接纳。先提交新帧，再检查前一绘制点及之前所有同队列上传。
      if (previous && !get(queue.reached(*previous)))
        completed(co_await queue.wait_until(*previous));
      previous = submitted;
      if (!more) {
        if (previous)
          completed(co_await queue.wait_until(*previous));
        co_return;
      }
      if (ready)
        h.timing.finish();
      CAORS_PROFILE_FRAME_MARK();
      continue;
    }
    auto receipt = get(exec.submit(d));
    granit_examples::check_submit(receipt);
    check(receipt.download.has_value());
    auto image = completed(co_await std::move(*receipt.download));
    completed(co_await queue.wait_until(receipt.observer->point()));
    auto bytes = image.bytes.view();
    if (!output.readback(ready_frames, window.get(), bytes, orbit, model))
      co_return;
    if (ready)
      h.timing.finish();
    CAORS_PROFILE_FRAME_MARK();
  }
}

struct loop {
  host& h;
  granit_examples::application app;
  bool quitting = false;
  loop(host& owner, caors::task<void> work) : h(owner), app(owner.root, std::move(work)) {}
  void cancel() {
    if (!quitting) {
      quitting = true;
      app.cancel();
    }
  }
  bool tick() {
    try {
      return app.tick([&] {
        if (h.decoder)
          return h.decoder->drain();
        const bool idle = h.files.drain();
        return h.worker.drain() && idle;
      });
    } catch (const stopped&) {
      if (!quitting)
        throw std::runtime_error("unexpected viewer cancellation");
      throw;
    }
  }
};

caors::string sample_path(bool helmet = false) {
  const char* base = SDL_GetBasePath();
  check(base != nullptr);
  return caors::string(base) +
         (helmet ? "assets/FlightHelmet/glTF/FlightHelmet.gltf" : "assets/Suzanne/Suzanne.gltf");
}
} // namespace
